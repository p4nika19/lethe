#include "client/core/managers/diagnostics_manager.h"

#include "common/logging/logger.h"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QNetworkRequest>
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
#include <utility>

namespace lethe::core {

using namespace Qt::StringLiterals;

namespace {

bool isCancelled(const std::shared_ptr<std::atomic<bool>>& cancelled) {
    return cancelled && cancelled->load(std::memory_order_acquire);
}

int probeTcpRttMs(
    const QHostAddress& addr,
    uint16_t port,
    int timeoutMs = 1500,
    const std::shared_ptr<std::atomic<bool>>& cancelled = nullptr) {
    if (addr.isNull() || port == 0 || isCancelled(cancelled)) {
        return kPingUnreachable;
    }

    QTcpSocket sock;
    QElapsedTimer timer;
    timer.start();
    sock.connectToHost(addr, port);

    while (timer.elapsed() < timeoutMs) {
        if (isCancelled(cancelled)) {
            sock.abort();
            return kPingUnknown;
        }
        const int remaining = std::max(1, static_cast<int>(timeoutMs - timer.elapsed()));
        if (sock.waitForConnected(std::min(100, remaining))) {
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
        if (sock.error() != QAbstractSocket::SocketTimeoutError) {
            sock.abort();
            return kPingUnreachable;
        }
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

int DiagnosticsManager::probeHostLatencyMs(
    const QString& rawHost,
    uint16_t port,
    const std::shared_ptr<std::atomic<bool>>& cancelled) {
    if (isCancelled(cancelled)) {
        return kPingUnknown;
    }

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
    if (!pingBin.isEmpty() && !isCancelled(cancelled)) {
        QProcess proc;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(u"LC_ALL"_s, u"C"_s);
        env.insert(u"LANG"_s, u"C"_s);
        proc.setProcessEnvironment(env);

        QStringList args;
        if (isLiteralIp) {
            args.append(literalAddr.protocol() == QAbstractSocket::IPv6Protocol ? u"-6"_s : u"-4"_s);
        }
        args << u"-n"_s << u"-c"_s << u"2"_s << u"-W"_s << u"2"_s << u"-i"_s << u"0.25"_s << u"--"_s << host;

        proc.start(pingBin, args);
        bool finished = false;
        QElapsedTimer waitTimer;
        waitTimer.start();
        while (waitTimer.elapsed() < 4500) {
            if (isCancelled(cancelled)) {
                proc.kill();
                proc.waitForFinished(200);
                return kPingUnknown;
            }
            if (proc.waitForFinished(100)) {
                finished = true;
                break;
            }
        }

        if (finished) {
            if (proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0) {
                const QString out = QString::fromUtf8(proc.readAllStandardOutput());
                const int parsed = parsePingOutputMs(out);
                if (parsed >= 0) {
                    return parsed;
                }
            }
        } else {
            proc.kill();
            proc.waitForFinished(200);
        }
    }

    if (isCancelled(cancelled)) {
        return kPingUnknown;
    }

    // 2. Fallback probe for ICMP-firewalled VPS hosts: TCP SYN-ACK or SYN-RST timing (IPv4 + IPv6)
    QList<QHostAddress> candidates;
    if (isLiteralIp) {
        candidates.append(literalAddr);
    } else {
        const QHostInfo info = QHostInfo::fromName(host);
        if (isCancelled(cancelled)) {
            return kPingUnknown;
        }
        if (info.error() != QHostInfo::NoError || info.addresses().isEmpty()) {
            return kPingUnreachable;
        }
        QHostAddress firstV4;
        QHostAddress firstV6;
        for (const auto& addr : info.addresses()) {
            if (addr.protocol() == QAbstractSocket::IPv4Protocol && firstV4.isNull()) {
                firstV4 = addr;
            } else if (addr.protocol() == QAbstractSocket::IPv6Protocol && firstV6.isNull()) {
                firstV6 = addr;
            }
        }
        if (!firstV4.isNull()) {
            candidates.append(firstV4);
        }
        if (!firstV6.isNull()) {
            candidates.append(firstV6);
        }
        if (candidates.isEmpty()) {
            candidates.append(info.addresses().first());
        }
    }

    for (const QHostAddress& targetAddr : candidates) {
        if (isCancelled(cancelled)) {
            return kPingUnknown;
        }
        if (port > 0) {
            const int rtt = probeTcpRttMs(targetAddr, port, 1500, cancelled);
            if (isCancelled(cancelled)) {
                return kPingUnknown;
            }
            if (rtt >= 0) {
                return rtt;
            }
        }
        if (port != 443) {
            const int rtt = probeTcpRttMs(targetAddr, 443, 1500, cancelled);
            if (isCancelled(cancelled)) {
                return kPingUnknown;
            }
            if (rtt >= 0) {
                return rtt;
            }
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
    m_cancelled->store(true, std::memory_order_release);
    if (m_activeIpReply) {
        m_activeIpReply->disconnect(this);
        m_activeIpReply->abort();
    }
    m_pingPool.clear();
    m_pingPool.waitForDone();
}

void DiagnosticsManager::runEnvironmentDoctor() {
    if (!m_daemon->isConnected()) {
        ipc::DoctorReport r;
        r.daemonReachable = false;
        r.checks.append({u"Daemon IPC"_s, false, u"lethed daemon not reachable"_s});
        m_lastDoctor = std::move(r);
        emit doctorReportReady(m_lastDoctor);
        return;
    }

    QPointer<DiagnosticsManager> guard(this);
    m_daemon->sendCommandAsync(u"doctor"_s, {}, [guard](std::expected<QJsonObject, QString> reply) {
        if (!guard) {
            return;
        }
        if (reply) {
            guard->m_lastDoctor = ipc::DoctorReport::fromJson(*reply);
        } else {
            guard->m_lastDoctor = ipc::DoctorReport{};
            guard->m_lastDoctor.checks.append({u"Daemon IPC"_s, false, reply.error()});
        }
        emit guard->doctorReportReady(guard->m_lastDoctor);
    });
}

void DiagnosticsManager::onPingCompleted(const QString& profileId, int latencyMs) {
    m_inFlightPings.remove(profileId);
    m_profiles->updatePing(profileId, latencyMs);
    emit profilePingUpdated(profileId, latencyMs);

    if (m_benchmarkRunning && m_benchmarkPendingIds.remove(profileId)) {
        if (latencyMs >= 0) {
            ++m_benchmarkReachable;
        }
        ++m_benchmarkCompleted;
        emit benchmarkProgress(m_benchmarkCompleted, m_benchmarkTotal);

        if (m_benchmarkPendingIds.isEmpty()) {
            m_benchmarkRunning = false;
            emit benchmarkFinished(m_benchmarkReachable, m_benchmarkTotal);
        }
    }
}

void DiagnosticsManager::probeProfileLatency(const QString& profileId) {
    if (m_inFlightPings.contains(profileId)) {
        return;
    }
    const TunnelProfile* p = m_profiles->findPtrById(profileId);
    if (!p) {
        return;
    }
    const QString host = p->config.peer.endpointHost;
    const uint16_t port = p->config.peer.endpointPort;

    m_inFlightPings.insert(profileId);
    m_profiles->updatePing(profileId, kPingInProgress);
    emit profilePingUpdated(profileId, kPingInProgress);

    DiagnosticsManager* self = this;
    auto cancelled = m_cancelled;
    (void)QtConcurrent::run(&m_pingPool, [self, cancelled, profileId, host, port] {
        if (isCancelled(cancelled)) {
            return;
        }
        const int rtt = probeHostLatencyMs(host, port, cancelled);
        if (isCancelled(cancelled)) {
            return;
        }
        QMetaObject::invokeMethod(self, [self, cancelled, profileId, rtt] {
            if (isCancelled(cancelled)) {
                return;
            }
            self->onPingCompleted(profileId, rtt);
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
    m_benchmarkReachable = 0;
    m_benchmarkTotal = static_cast<int>(list.size());
    m_benchmarkPendingIds.clear();
    emit benchmarkProgress(0, m_benchmarkTotal);

    log::info(u"Diagnostics"_s, u"Pinging %1 loaded profile endpoint(s)"_s.arg(list.size()));
    DiagnosticsManager* self = this;
    auto cancelled = m_cancelled;

    for (const auto& p : list) {
        const QString id = p.id;
        m_benchmarkPendingIds.insert(id);

        if (m_inFlightPings.contains(id)) {
            // Reuse the already-running probe instead of spawning a duplicate worker
            continue;
        }

        const QString host = p.config.peer.endpointHost;
        const uint16_t port = p.config.peer.endpointPort;

        m_inFlightPings.insert(id);
        m_profiles->updatePing(id, kPingInProgress);
        emit profilePingUpdated(id, kPingInProgress);

        (void)QtConcurrent::run(&m_pingPool, [self, cancelled, id, host, port] {
            if (isCancelled(cancelled)) {
                return;
            }
            const int rtt = probeHostLatencyMs(host, port, cancelled);
            if (isCancelled(cancelled)) {
                return;
            }
            QMetaObject::invokeMethod(self, [self, cancelled, id, rtt] {
                if (isCancelled(cancelled)) {
                    return;
                }
                self->onPingCompleted(id, rtt);
            }, Qt::QueuedConnection);
        });
    }
}

void DiagnosticsManager::checkPublicIpAndDns() {
    const quint64 gen = ++m_probeGen;
    if (m_activeIpReply) {
        m_activeIpReply->disconnect(this);
        m_activeIpReply->abort();
        m_activeIpReply->deleteLater();
        m_activeIpReply = nullptr;
    }

    m_lastNetProbe = NetworkProbeResult{};
    m_probePendingCount = 2;

    auto finishOne = [this] {
        m_hasNetworkProbe = true;
        emit networkProbeReady(m_lastNetProbe);
        if (m_probePendingCount > 0) {
            --m_probePendingCount;
            if (m_probePendingCount == 0) {
                emit networkProbeFinished(m_lastNetProbe);
            }
        }
    };

    // Measure DNS resolution latency
    auto dnsTimer = std::make_shared<QElapsedTimer>();
    dnsTimer->start();
    QHostInfo::lookupHost(u"one.one.one.one"_s, this,
        [this, gen, dnsTimer, finishOne](const QHostInfo& info) {
            if (gen != m_probeGen) {
                return;
            }
            m_lastNetProbe.dnsResolvedOk = (info.error() == QHostInfo::NoError && !info.addresses().isEmpty());
            m_lastNetProbe.dnsLatencyMs = m_lastNetProbe.dnsResolvedOk
                ? static_cast<int>(dnsTimer->elapsed())
                : -1;
            finishOne();
        });

    // Query external IP endpoint with short timeout
    QNetworkRequest req(QUrl(u"https://api.ipify.org?format=json"_s));
    req.setTransferTimeout(4500);
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  u"Lethe/"_s + QString::fromLatin1(LETHE_VERSION_STR));

    QNetworkReply* reply = m_nam.get(req);
    m_activeIpReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, gen, reply, finishOne] {
        if (m_activeIpReply == reply) {
            m_activeIpReply = nullptr;
        }
        reply->deleteLater();
        if (gen != m_probeGen) {
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            m_lastNetProbe.error = reply->errorString();
        } else {
            const auto doc = QJsonDocument::fromJson(reply->readAll());
            m_lastNetProbe.publicIpv4 = doc.object().value(u"ip"_s).toString();
        }
        finishOne();
    });
}

} // namespace lethe::core
