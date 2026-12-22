#include "client/core/managers/diagnostics_manager.h"

#include "common/logging/logger.h"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>

namespace lethe::core {

using namespace Qt::StringLiterals;

namespace {

int probeTcpRttMs(const QHostAddress& addr, uint16_t port, int timeoutMs = 1500) {
    if (addr.isNull() || port == 0) {
        return kPingUnreachable;
    }
    QTcpSocket sock;
    QElapsedTimer timer;
    timer.start();
    sock.connectToHost(addr, port);
    if (sock.waitForConnected(timeoutMs)) {
        const int rtt = static_cast<int>(timer.elapsed());
        sock.abort();
        return std::max(1, rtt);
    }
    // A remote TCP RST (ConnectionRefused) proves host reachability and gives exact RTT
    // even when ICMP is dropped and the endpoint only listens on UDP.
    if (sock.error() == QAbstractSocket::ConnectionRefusedError) {
        const int rtt = static_cast<int>(timer.elapsed());
        sock.abort();
        return std::max(1, rtt);
    }
    sock.abort();
    return kPingUnreachable;
}

} // namespace

int DiagnosticsManager::parsePingOutputMs(const QString& output) {
    // Match summary line:
    //   Linux iputils: "rtt min/avg/max/mdev = 64.855/66.835/68.815/1.980 ms"
    //   BSD/macOS:     "round-trip min/avg/max/stddev = 12.1/14.3/16.2/1.5 ms"
    static const QRegularExpression summaryRe(
        uR"((?:rtt|round-trip)\s+min/avg/max/\S+\s*=\s*([0-9]+(?:\.[0-9]+)?)/([0-9]+(?:\.[0-9]+)?)/([0-9]+(?:\.[0-9]+)?))"_s);
    const auto sm = summaryRe.match(output);
    if (sm.hasMatch()) {
        bool ok = false;
        const double avgMs = sm.captured(2).toDouble(&ok);
        if (ok && avgMs >= 0.0) {
            return std::max(1, static_cast<int>(std::lround(avgMs)));
        }
    }

    // Fallback: collect individual "time=42.3 ms" or "time<1 ms" replies
    static const QRegularExpression lineRe(uR"(time\s*([=<])\s*([0-9]+(?:\.[0-9]+)?))"_s);
    auto it = lineRe.globalMatch(output);
    double sum = 0.0;
    int count = 0;
    while (it.hasNext()) {
        const auto m = it.next();
        bool ok = false;
        const double val = m.captured(2).toDouble(&ok);
        if (ok && val >= 0.0) {
            sum += val;
            ++count;
        }
    }
    if (count > 0) {
        return std::max(1, static_cast<int>(std::lround(sum / static_cast<double>(count))));
    }
    return kPingUnknown;
}

int DiagnosticsManager::probeHostLatencyMs(const QString& rawHost, uint16_t port) {
    QString host = rawHost.trimmed();
    if (host.startsWith(u'[') && host.endsWith(u']') && host.size() > 2) {
        host = host.mid(1, host.size() - 2);
    }
    if (host.isEmpty()) {
        return kPingUnreachable;
    }

    QHostAddress literalAddr;
    const bool isLiteralIp = literalAddr.setAddress(host);

    // 1. Primary probe: ICMP Echo via system `ping` with forced C locale (immune to localized output)
    const QString pingBin = QStandardPaths::findExecutable(u"ping"_s);
    if (!pingBin.isEmpty()) {
        QProcess proc;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(u"LC_ALL"_s, u"C"_s);
        env.insert(u"LANG"_s, u"C"_s);
        proc.setProcessEnvironment(env);

        QStringList args;
        if (isLiteralIp) {
            args.append(literalAddr.protocol() == QAbstractSocket::IPv6Protocol ? u"-6"_s : u"-4"_s);
        }
        args << u"-n"_s << u"-c"_s << u"2"_s << u"-W"_s << u"2"_s << u"-i"_s << u"0.25"_s << host;

        QElapsedTimer timer;
        timer.start();
        proc.start(pingBin, args);
        if (proc.waitForFinished(4500)) {
            if (proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0) {
                const QString out = QString::fromUtf8(proc.readAllStandardOutput());
                const int parsed = parsePingOutputMs(out);
                if (parsed >= 0) {
                    return parsed;
                }
                return std::max(1, static_cast<int>(timer.elapsed()));
            }
        } else {
            proc.kill();
            proc.waitForFinished(500);
        }
    }

    // 2. Fallback probe for ICMP-firewalled VPS hosts: TCP SYN-ACK or SYN-RST timing
    QHostAddress targetAddr = literalAddr;
    if (!isLiteralIp) {
        const QHostInfo info = QHostInfo::fromName(host);
        if (info.error() != QHostInfo::NoError || info.addresses().isEmpty()) {
            return kPingUnreachable;
        }
        targetAddr = info.addresses().first();
    }

    if (port > 0) {
        const int rtt = probeTcpRttMs(targetAddr, port, 1500);
        if (rtt >= 0) {
            return rtt;
        }
    }
    if (port != 443) {
        const int rtt = probeTcpRttMs(targetAddr, 443, 1500);
        if (rtt >= 0) {
            return rtt;
        }
    }

    return kPingUnreachable;
}

DiagnosticsManager::DiagnosticsManager(
    DaemonClient* daemonClient,
    ProfileManager* profileManager,
    QObject* parent)
    : QObject(parent),
      m_daemon(daemonClient),
      m_profiles(profileManager) {
    m_pingPool.setMaxThreadCount(8);
}

DiagnosticsManager::~DiagnosticsManager() {
    m_cancelled->store(true, std::memory_order_relaxed);
    m_pingPool.clear();
    m_pingPool.waitForDone(2000);
}

void DiagnosticsManager::runEnvironmentDoctor() {
    if (!m_daemon->isConnected()) {
        ipc::DoctorReport r;
        r.daemonReachable = false;
        r.checks.append({u"Daemon IPC"_s, false, u"lethed daemon not reachable"_s});
        m_lastDoctor = r;
        emit doctorReportReady(m_lastDoctor);
        return;
    }

    m_daemon->sendCommandAsync(u"doctor"_s, {}, [this](std::expected<QJsonObject, QString> reply) {
        if (reply) {
            m_lastDoctor = ipc::DoctorReport::fromJson(*reply);
        } else {
            m_lastDoctor = ipc::DoctorReport{};
            m_lastDoctor.checks.append({u"Daemon IPC"_s, false, reply.error()});
        }
        emit doctorReportReady(m_lastDoctor);
    });
}

void DiagnosticsManager::probeProfileLatency(const QString& profileId) {
    if (m_inFlightPings.contains(profileId)) {
        return;
    }
    auto p = m_profiles->findById(profileId);
    if (!p) {
        return;
    }
    const QString host = p->config.peer.endpointHost;
    const uint16_t port = p->config.peer.endpointPort;

    m_inFlightPings.insert(profileId);
    m_profiles->updatePing(profileId, kPingInProgress);
    emit profilePingUpdated(profileId, kPingInProgress);

    QPointer<DiagnosticsManager> guard(this);
    auto cancelled = m_cancelled;
    (void)QtConcurrent::run(&m_pingPool, [guard, cancelled, profileId, host, port]() {
        if (cancelled->load(std::memory_order_relaxed)) {
            return;
        }
        const int rtt = probeHostLatencyMs(host, port);
        if (cancelled->load(std::memory_order_relaxed)) {
            return;
        }
        QMetaObject::invokeMethod(guard.data(), [guard, cancelled, profileId, rtt]() {
            if (!guard || cancelled->load(std::memory_order_relaxed)) {
                return;
            }
            guard->m_inFlightPings.remove(profileId);
            guard->m_profiles->updatePing(profileId, rtt);
            emit guard->profilePingUpdated(profileId, rtt);
        }, Qt::QueuedConnection);
    });
}

void DiagnosticsManager::benchmarkAllProfiles() {
    if (m_benchmarkRunning) {
        return;
    }
    const auto list = m_profiles->profiles();
    if (list.isEmpty()) {
        emit benchmarkFinished(0, 0);
        return;
    }

    m_benchmarkRunning = true;
    m_benchmarkCompleted = 0;
    m_benchmarkTotal = static_cast<int>(list.size());
    emit benchmarkProgress(0, m_benchmarkTotal);

    log::info(u"Diagnostics"_s, u"Pinging %1 loaded profile endpoint(s)"_s.arg(list.size()));
    auto remaining = std::make_shared<std::atomic<int>>(m_benchmarkTotal);
    auto reachable = std::make_shared<std::atomic<int>>(0);
    QPointer<DiagnosticsManager> guard(this);
    auto cancelled = m_cancelled;

    for (const auto& p : list) {
        const QString id = p.id;
        const QString host = p.config.peer.endpointHost;
        const uint16_t port = p.config.peer.endpointPort;

        m_inFlightPings.insert(id);
        m_profiles->updatePing(id, kPingInProgress);
        emit profilePingUpdated(id, kPingInProgress);

        (void)QtConcurrent::run(&m_pingPool, [guard, cancelled, id, host, port, remaining, reachable]() {
            if (cancelled->load(std::memory_order_relaxed)) {
                return;
            }
            const int rtt = probeHostLatencyMs(host, port);
            if (rtt >= 0) {
                reachable->fetch_add(1);
            }
            if (cancelled->load(std::memory_order_relaxed)) {
                return;
            }
            QMetaObject::invokeMethod(guard.data(), [guard, cancelled, id, rtt, remaining, reachable]() {
                if (!guard || cancelled->load(std::memory_order_relaxed)) {
                    return;
                }
                guard->m_inFlightPings.remove(id);
                guard->m_profiles->updatePing(id, rtt);
                emit guard->profilePingUpdated(id, rtt);

                const int left = remaining->fetch_sub(1) - 1;
                guard->m_benchmarkCompleted = guard->m_benchmarkTotal - left;
                emit guard->benchmarkProgress(guard->m_benchmarkCompleted, guard->m_benchmarkTotal);

                if (left == 0) {
                    guard->m_benchmarkRunning = false;
                    emit guard->benchmarkFinished(reachable->load(), guard->m_benchmarkTotal);
                }
            }, Qt::QueuedConnection);
        });
    }
}

void DiagnosticsManager::checkPublicIpAndDns() {
    m_lastNetProbe = NetworkProbeResult{};

    // Measure DNS resolution latency
    auto dnsTimer = std::make_shared<QElapsedTimer>();
    dnsTimer->start();
    QHostInfo::lookupHost(u"one.one.one.one"_s, this, [this, dnsTimer](const QHostInfo& info) {
        m_lastNetProbe.dnsResolvedOk = (info.error() == QHostInfo::NoError && !info.addresses().isEmpty());
        m_lastNetProbe.dnsLatencyMs = m_lastNetProbe.dnsResolvedOk ? static_cast<int>(dnsTimer->elapsed()) : -1;
        emit networkProbeReady(m_lastNetProbe);
    });

    // Query external IP endpoint with short timeout
    QNetworkRequest req(QUrl(u"https://api.ipify.org?format=json"_s));
    req.setTransferTimeout(4500);
    req.setHeader(QNetworkRequest::UserAgentHeader, u"Lethe/0.1"_s);

    QNetworkReply* reply = m_nam.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            m_lastNetProbe.error = reply->errorString();
        } else {
            const auto doc = QJsonDocument::fromJson(reply->readAll());
            m_lastNetProbe.publicIpv4 = doc.object().value(u"ip"_s).toString();
        }
        emit networkProbeReady(m_lastNetProbe);
    });
}

} // namespace lethe::core
