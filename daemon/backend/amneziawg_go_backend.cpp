#include "daemon/backend/amneziawg_go_backend.h"

#include "common/logging/logger.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QThread>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

namespace {

constexpr auto kUapiRunDir = "/var/run/amneziawg";

bool parseErrnoZero(const QByteArray& resp) {
    for (const QByteArray& rawLine : resp.split('\n')) {
        const QByteArray line = rawLine.trimmed();
        if (line.startsWith("errno=")) {
            return line.mid(6).toInt() == 0;
        }
    }
    return false;
}

} // namespace

AmneziaWgGoBackend::AmneziaWgGoBackend() = default;

AmneziaWgGoBackend::~AmneziaWgGoBackend() {
    if (!m_activeIfName.isEmpty()) {
        (void)down(m_activeIfName);
    }
}

QString AmneziaWgGoBackend::locateBinary() {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).filePath(u"amneziawg-go"_s),
        u"/usr/local/bin/amneziawg-go"_s,
        u"/usr/bin/amneziawg-go"_s,
        u"/opt/lethe/bin/amneziawg-go"_s,
        u"/opt/AmneziaVPN/bin/amneziawg-go"_s,
    };

    for (const QString& path : candidates) {
        const QFileInfo fi(path);
        if (fi.exists() && fi.isExecutable()) {
            return fi.absoluteFilePath();
        }
    }

    const QString inPath = QStandardPaths::findExecutable(u"amneziawg-go"_s);
    if (!inPath.isEmpty()) {
        return inPath;
    }
    return {};
}

bool AmneziaWgGoBackend::isKernelModuleLoaded() {
    QFile f(u"/proc/modules"_s);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray data = f.readAll();
    return data.contains("amneziawg ");
}

QString AmneziaWgGoBackend::uapiSocketPath(const QString& ifName) {
    return u"%1/%2.sock"_s.arg(QString::fromLatin1(kUapiRunDir), ifName);
}

QString AmneziaWgGoBackend::name() const {
    return u"amneziawg-go"_s;
}

bool AmneziaWgGoBackend::isActive() const {
    return m_process && m_process->state() == QProcess::Running;
}

bool AmneziaWgGoBackend::waitForSocket(const QString& socketPath, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();

    const QByteArray pathBytes = socketPath.toUtf8();
    if (pathBytes.size() >= static_cast<qsizetype>(sizeof(sockaddr_un::sun_path))) {
        return false;
    }

    while (timer.elapsed() < timeoutMs) {
        if (QFileInfo::exists(socketPath)) {
            const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
            if (fd >= 0) {
                sockaddr_un addr{};
                addr.sun_family = AF_UNIX;
                std::memcpy(addr.sun_path, pathBytes.constData(), static_cast<size_t>(pathBytes.size()));
                const int rc = ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
                ::close(fd);
                if (rc == 0) {
                    return true;
                }
            }
        }
        QThread::msleep(50);
    }
    return false;
}

std::expected<QByteArray, QString> AmneziaWgGoBackend::sendUapi(
    const QString& socketPath,
    const QByteArray& payload,
    int timeoutMs) {
    const QByteArray pathBytes = socketPath.toUtf8();
    if (pathBytes.size() >= static_cast<qsizetype>(sizeof(sockaddr_un::sun_path))) {
        return std::unexpected(u"UAPI socket path too long: %1"_s.arg(socketPath));
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return std::unexpected(u"Failed to create AF_UNIX socket for UAPI"_s);
    }

    timeval tv{};
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, pathBytes.constData(), static_cast<size_t>(pathBytes.size()));

    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return std::unexpected(u"Failed to connect to UAPI socket %1"_s.arg(socketPath));
    }

    qsizetype sent = 0;
    while (sent < payload.size()) {
        const ssize_t n = ::send(fd, payload.constData() + sent,
                                 static_cast<size_t>(payload.size() - sent), MSG_NOSIGNAL);
        if (n <= 0) {
            ::close(fd);
            return std::unexpected(u"Failed writing UAPI command"_s);
        }
        sent += n;
    }

    QByteArray response;
    char buf[4096];
    while (true) {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) {
            break;
        }
        response.append(buf, static_cast<qsizetype>(n));
        if (response.endsWith("\n\n")) {
            break;
        }
    }

    ::close(fd);
    if (response.isEmpty()) {
        return std::unexpected(u"Empty response from UAPI socket"_s);
    }
    return response;
}

std::expected<void, QString> AmneziaWgGoBackend::up(
    const QString& ifName,
    const protocol::TunnelConfig& config,
    const QString& resolvedEndpointIp,
    const QStringList& allowedIps) {
    if (isActive()) {
        (void)down(m_activeIfName);
    }

    const QString bin = locateBinary();
    if (bin.isEmpty()) {
        return std::unexpected(
            u"amneziawg-go binary not found in PATH or standard directories. Install amneziawg-go or enable Simulation Mode in Settings."_s);
    }

    QDir().mkpath(QString::fromLatin1(kUapiRunDir));
    const QString sockPath = uapiSocketPath(ifName);
    QFile::remove(sockPath);

    m_process = std::make_unique<QProcess>();
    m_process->setProgram(bin);
    m_process->setArguments({u"-f"_s, ifName});
    m_process->setProcessChannelMode(QProcess::MergedChannels);

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    m_process->setProcessEnvironment(env);

    QObject::connect(m_process.get(), &QProcess::readyReadStandardOutput, [proc = m_process.get()]() {
        const QString text = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
        if (!text.isEmpty()) {
            log::debug(u"amneziawg-go"_s, text);
        }
    });

    log::info(u"Backend"_s, u"Launching %1 -f %2"_s.arg(bin, ifName));
    m_process->start();
    if (!m_process->waitForStarted(3000)) {
        const QString err = m_process->errorString();
        m_process.reset();
        return std::unexpected(u"Failed to start amneziawg-go: %1"_s.arg(err));
    }

    if (!waitForSocket(sockPath, 5000)) {
        const QString procErr = QString::fromUtf8(m_process->readAllStandardOutput()).trimmed();
        (void)down(ifName);
        return std::unexpected(
            u"Timed out waiting for UAPI socket %1 (%2)"_s.arg(
                sockPath, procErr.isEmpty() ? u"requires root / CAP_NET_ADMIN and /dev/net/tun"_s : procErr));
    }

    constexpr uint32_t kTunnelFwmark = 0xca6cU; // 51820 — marks encrypted WG transport for policy bypass
    auto ifaceCmd = protocol::serializeUapiInterface(config, true, kTunnelFwmark);
    if (!ifaceCmd) {
        (void)down(ifName);
        return std::unexpected(ifaceCmd.error());
    }
    auto ifaceResp = sendUapi(sockPath, *ifaceCmd);
    if (!ifaceResp || !parseErrnoZero(*ifaceResp)) {
        (void)down(ifName);
        return std::unexpected(u"UAPI device configuration rejected: %1"_s.arg(
            ifaceResp ? QString::fromLatin1(ifaceResp->trimmed()) : ifaceResp.error()));
    }

    auto peerCmd = protocol::serializeUapiPeer(config, resolvedEndpointIp, allowedIps);
    if (!peerCmd) {
        (void)down(ifName);
        return std::unexpected(peerCmd.error());
    }
    auto peerResp = sendUapi(sockPath, *peerCmd);
    if (!peerResp || !parseErrnoZero(*peerResp)) {
        (void)down(ifName);
        return std::unexpected(u"UAPI peer configuration rejected: %1"_s.arg(
            peerResp ? QString::fromLatin1(peerResp->trimmed()) : peerResp.error()));
    }

    m_activeIfName = ifName;
    m_activePeerPubKey = config.peer.publicKey;
    log::info(u"UAPI"_s, u"Configured interface %1 (%2)"_s.arg(
        ifName, protocol::versionToDisplay(config.detectVersion())));
    return {};
}

std::expected<void, QString> AmneziaWgGoBackend::down(const QString& ifName) {
    const QString targetIf = ifName.isEmpty() ? m_activeIfName : ifName;
    const QString sockPath = uapiSocketPath(targetIf);

    if (!m_activePeerPubKey.isEmpty() && QFileInfo::exists(sockPath)) {
        if (auto rm = protocol::serializeUapiRemovePeer(m_activePeerPubKey)) {
            (void)sendUapi(sockPath, *rm, 1000);
        }
    }

    if (m_process) {
        if (m_process->state() != QProcess::NotRunning) {
            m_process->terminate();
            if (!m_process->waitForFinished(3000)) {
                m_process->kill();
                m_process->waitForFinished(1000);
            }
        }
        m_process.reset();
    }

    if (!targetIf.isEmpty()) {
        QFile::remove(sockPath);
    }
    m_activeIfName.clear();
    m_activePeerPubKey.clear();
    return {};
}

std::expected<protocol::UapiDeviceStatus, QString> AmneziaWgGoBackend::queryStatus(
    const QString& ifName) {
    if (!isActive()) {
        return std::unexpected(u"amneziawg-go process is not running"_s);
    }
    const QString sockPath = uapiSocketPath(ifName.isEmpty() ? m_activeIfName : ifName);
    auto resp = sendUapi(sockPath, QByteArrayLiteral("get=1\n\n"), 2000);
    if (!resp) {
        return std::unexpected(resp.error());
    }
    return protocol::parseUapiStatus(*resp);
}

} // namespace lethe::daemon
