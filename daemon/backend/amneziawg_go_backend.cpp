#include "daemon/backend/amneziawg_go_backend.h"

#include "common/crypto/keys.h"
#include "common/ipc/ipc_protocol.h"
#include "common/logging/logger.h"
#include "daemon/network/netlink_route_manager.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStandardPaths>

#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

namespace {

constexpr auto kUapiRunDir = "/var/run/amneziawg";
constexpr qsizetype kMaxUapiResponseBytes = 1024LL * 1024;

bool isTrustedExecutable(const QString& path) {
    const QByteArray raw = QFile::encodeName(path);
    struct stat st {};
    if (::stat(raw.constData(), &st) != 0) {
        return false;
    }
    if (!S_ISREG(st.st_mode) || (st.st_mode & S_IXUSR) == 0) {
        return false;
    }
    if (::geteuid() == 0) {
        constexpr mode_t kGroupOtherWrite = static_cast<mode_t>(S_IWGRP) | static_cast<mode_t>(S_IWOTH);
        if (st.st_uid != 0 || (st.st_mode & kGroupOtherWrite) != 0) {
            return false;
        }
        const QByteArray parentRaw = QFile::encodeName(QFileInfo(path).absolutePath());
        struct stat pst {};
        if (::stat(parentRaw.constData(), &pst) != 0 || pst.st_uid != 0
            || (pst.st_mode & kGroupOtherWrite) != 0) {
            return false;
        }
    }
    return true;
}

bool parseErrnoZero(const QByteArray& resp) {
    qsizetype pos = 0;
    while (pos < resp.size()) {
        qsizetype nl = resp.indexOf('\n', pos);
        if (nl < 0) {
            nl = resp.size();
        }
        const QByteArrayView line = QByteArrayView(resp).sliced(pos, nl - pos).trimmed();
        pos = nl + 1;
        if (line.startsWith("errno=")) {
            bool ok = false;
            const int code = line.sliced(6).toInt(&ok);
            return ok && code == 0;
        }
    }
    return false;
}

void setSocketTimeout(int fd, int optName, qint64 remainingMs) {
    const qint64 clamped = std::max<qint64>(1, remainingMs);
    timeval tv{};
    tv.tv_sec = static_cast<time_t>(clamped / 1000LL);
    tv.tv_usec = static_cast<suseconds_t>((clamped % 1000LL) * 1000LL);
    ::setsockopt(fd, SOL_SOCKET, optName, &tv, sizeof(tv));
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
        u"/usr/local/bin/amneziawg-go"_s,
        u"/usr/bin/amneziawg-go"_s,
        u"/opt/lethe/bin/amneziawg-go"_s,
        u"/opt/AmneziaVPN/bin/amneziawg-go"_s,
        QDir(appDir).filePath(u"amneziawg-go"_s),
    };

    for (const QString& path : candidates) {
        if (isTrustedExecutable(path)) {
            return QFileInfo(path).absoluteFilePath();
        }
    }

    if (::geteuid() != 0) {
        QString inPath = QStandardPaths::findExecutable(u"amneziawg-go"_s);
        if (!inPath.isEmpty()) {
            return inPath;
        }
    }
    return {};
}

bool AmneziaWgGoBackend::isKernelModuleLoaded() {
    QFile f(u"/proc/modules"_s);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    while (!f.atEnd()) {
        const QByteArray line = f.readLine();
        if (line.startsWith("amneziawg ")) {
            return true;
        }
    }
    return false;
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

bool AmneziaWgGoBackend::waitForSocket(const QString& socketPath, QProcess* proc, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();

    const QByteArray pathBytes = socketPath.toUtf8();
    if (pathBytes.size() >= static_cast<qsizetype>(sizeof(sockaddr_un::sun_path))) {
        return false;
    }

    while (timer.elapsed() < timeoutMs) {
        if (proc && proc->state() == QProcess::NotRunning) {
            return false;
        }
        struct stat st {};
        if (::lstat(pathBytes.constData(), &st) == 0 && S_ISSOCK(st.st_mode)) {
            const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
            if (fd >= 0) {
                sockaddr_un addr{};
                addr.sun_family = AF_UNIX;
                std::memcpy(addr.sun_path, pathBytes.constData(), static_cast<size_t>(pathBytes.size()));
                int rc = -1;
                do {
                    rc = ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
                } while (rc != 0 && errno == EINTR);
                ::close(fd);
                if (rc == 0) {
                    return true;
                }
            }
        }
        if (proc) {
            if (proc->waitForFinished(50)) {
                return false;
            }
        } else {
            ::usleep(50000);
        }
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

    QElapsedTimer deadline;
    deadline.start();
    setSocketTimeout(fd, SO_RCVTIMEO, timeoutMs);
    setSocketTimeout(fd, SO_SNDTIMEO, timeoutMs);

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, pathBytes.constData(), static_cast<size_t>(pathBytes.size()));

    int connRc = -1;
    do {
        connRc = ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    } while (connRc != 0 && errno == EINTR);
    if (connRc != 0) {
        const int err = errno;
        ::close(fd);
        return std::unexpected(u"Failed to connect to UAPI socket %1: %2"_s.arg(
            socketPath, QString::fromLocal8Bit(std::strerror(err))));
    }

    qsizetype sent = 0;
    while (sent < payload.size()) {
        const qint64 rem = timeoutMs - deadline.elapsed();
        if (rem <= 0) {
            ::close(fd);
            return std::unexpected(u"Timed out writing UAPI command"_s);
        }
        setSocketTimeout(fd, SO_SNDTIMEO, rem);
        const ssize_t n = ::send(fd, payload.constData() + sent,
                                 static_cast<size_t>(payload.size() - sent), MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            const int err = errno;
            ::close(fd);
            return std::unexpected(u"Failed writing UAPI command: %1"_s.arg(
                QString::fromLocal8Bit(std::strerror(err))));
        }
        if (n == 0) {
            ::close(fd);
            return std::unexpected(u"UAPI socket closed during write"_s);
        }
        sent += n;
    }

    QByteArray response;
    char buf[4096];
    while (true) {
        const qint64 rem = timeoutMs - deadline.elapsed();
        if (rem <= 0) {
            ::close(fd);
            return std::unexpected(u"Timed out reading UAPI response"_s);
        }
        setSocketTimeout(fd, SO_RCVTIMEO, rem);
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            const int err = errno;
            ::close(fd);
            return std::unexpected(u"UAPI recv failed: %1"_s.arg(
                QString::fromLocal8Bit(std::strerror(err))));
        }
        if (n == 0) {
            break;
        }
        if (response.size() + n > kMaxUapiResponseBytes) {
            ::close(fd);
            return std::unexpected(u"UAPI response exceeded 1 MiB safety limit"_s);
        }
        response.append(buf, static_cast<qsizetype>(n));
        if (response.endsWith("\n\n")) {
            break;
        }
    }

    ::close(fd);
    if (response.isEmpty() || !response.endsWith("\n\n")) {
        return std::unexpected(u"Incomplete response from UAPI socket"_s);
    }
    return response;
}

std::expected<void, QString> AmneziaWgGoBackend::up(
    const QString& ifName,
    const protocol::TunnelConfig& config,
    const QString& resolvedEndpointIp,
    const QStringList& allowedIps) {
    if (!ipc::isValidTunnelInterfaceName(ifName)) {
        return std::unexpected(u"Invalid tunnel interface name '%1'"_s.arg(ifName));
    }

    if (isActive()) {
        (void)down(m_activeIfName);
    }

    const QString bin = locateBinary();
    if (bin.isEmpty()) {
        return std::unexpected(
            u"amneziawg-go binary not found in trusted system directories. Install amneziawg-go or enable Simulation Mode in Settings."_s);
    }

    QDir().mkpath(QString::fromLatin1(kUapiRunDir));
    if (::geteuid() == 0) {
        (void)::chmod(kUapiRunDir, 0700);
    }
    const QString sockPath = uapiSocketPath(ifName);
    QFile::remove(sockPath);

    m_process = std::make_unique<QProcess>();
    m_process->setProgram(bin);
    m_process->setArguments({u"-f"_s, ifName});
    m_process->setProcessChannelMode(QProcess::MergedChannels);

    // Minimal sanitized environment (prevents env leakage and debug log storms)
    QProcessEnvironment env;
    env.insert(u"PATH"_s, u"/usr/sbin:/usr/bin:/sbin:/bin"_s);
    env.insert(u"LOG_LEVEL"_s, u"error"_s);
    m_process->setProcessEnvironment(env);

    QObject::connect(m_process.get(), &QProcess::readyReadStandardOutput, [proc = m_process.get()] {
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

    if (!waitForSocket(sockPath, m_process.get(), 5000)) {
        const QString procErr = QString::fromUtf8(m_process->readAllStandardOutput()).trimmed();
        (void)down(ifName);
        return std::unexpected(
            u"Timed out waiting for UAPI socket %1 (%2)"_s.arg(
                sockPath, procErr.isEmpty() ? u"requires root / CAP_NET_ADMIN and /dev/net/tun"_s : procErr));
    }

    auto ifaceCmd = protocol::serializeUapiInterface(
        config, true, NetlinkRouteManager::kTunnelTransportMark);
    if (!ifaceCmd) {
        (void)down(ifName);
        return std::unexpected(ifaceCmd.error());
    }
    auto ifaceResp = sendUapi(sockPath, *ifaceCmd);
    crypto::secureWipe(*ifaceCmd);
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
    crypto::secureWipe(*peerCmd);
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
    const bool validIf = ipc::isValidTunnelInterfaceName(targetIf);
    const QString sockPath = validIf ? uapiSocketPath(targetIf) : QString{};

    if (!m_activePeerPubKey.isEmpty() && !sockPath.isEmpty() && QFileInfo::exists(sockPath)) {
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

    if (!sockPath.isEmpty()) {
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
    const QString targetIf = ifName.isEmpty() ? m_activeIfName : ifName;
    if (!ipc::isValidTunnelInterfaceName(targetIf)) {
        return std::unexpected(u"Invalid interface name for UAPI query"_s);
    }
    const QString sockPath = uapiSocketPath(targetIf);
    auto resp = sendUapi(sockPath, QByteArrayLiteral("get=1\n\n"), 2000);
    if (!resp) {
        return std::unexpected(resp.error());
    }
    return protocol::parseUapiStatus(*resp);
}

} // namespace lethe::daemon
