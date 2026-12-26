#include "daemon/ipc/daemon_ipc_server.h"

#include "common/ipc/ipc_protocol.h"
#include "common/logging/logger.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>

#include <grp.h>
#include <pwd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <vector>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

namespace {

constexpr int kMaxConcurrentClients = 32;
constexpr qsizetype kMaxClientReadBufferBytes = 4LL * 1024 * 1024;
constexpr qint64 kDropTelemetryWriteQueueBytes = 256LL * 1024;
constexpr qint64 kAbortClientWriteQueueBytes = 1024LL * 1024;

bool isSharedSystemDir(const QString& dir) {
    return dir == u"/"_s || dir == u"/tmp"_s || dir == u"/var/tmp"_s
        || dir == u"/run"_s || dir == u"/var/run"_s;
}

bool userInPrivilegedGroup(uid_t uid, gid_t primaryGid) {
    struct passwd pwd {};
    struct passwd* pw = nullptr;
    std::vector<char> buf(4096);
    if (::getpwuid_r(uid, &pwd, buf.data(), buf.size(), &pw) != 0 || !pw) {
        return false;
    }

    int ngroups = 64;
    std::vector<gid_t> groups(static_cast<size_t>(ngroups));
    if (::getgrouplist(pw->pw_name, primaryGid, groups.data(), &ngroups) < 0) {
        groups.resize(static_cast<size_t>(ngroups));
        if (::getgrouplist(pw->pw_name, primaryGid, groups.data(), &ngroups) < 0) {
            return false;
        }
    } else {
        groups.resize(static_cast<size_t>(ngroups));
    }

    for (const char* grpName : {"lethe", "wheel", "sudo"}) {
        struct group* gr = ::getgrnam(grpName);
        if (!gr) {
            continue;
        }
        for (const gid_t g : groups) {
            if (g == gr->gr_gid) {
                return true;
            }
        }
    }
    return false;
}

bool hasActiveLocalDesktopSession(uid_t uid) {
    // Reject system/service accounts (1..999) and nobody (65534)
    if (uid < 1000 || uid == 65534) {
        return false;
    }
    // Check systemd-logind user state file first
    QFile stateFile(u"/run/systemd/users/%1"_s.arg(static_cast<qulonglong>(uid)));
    if (stateFile.open(QIODevice::ReadOnly)) {
        const QByteArray data = stateFile.readAll();
        if (data.contains("STATE=active") || data.contains("STATE=online")) {
            return true;
        }
    }
    // Fallback for non-logind Linux desktops: verify owned XDG runtime dir exists
    struct stat st {};
    const QByteArray runtimeDir = u"/run/user/%1"_s.arg(static_cast<qulonglong>(uid)).toUtf8();
    if (::stat(runtimeDir.constData(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == uid) {
        return true;
    }
    return false;
}

} // namespace

DaemonIpcServer::DaemonIpcServer(TunnelDaemon* daemon, QObject* parent)
    : QObject(parent), m_daemon(daemon) {
    connect(&m_server, &QLocalServer::newConnection, this, &DaemonIpcServer::onNewConnection);

    if (m_daemon) {
        connect(m_daemon, &TunnelDaemon::stateChanged, this, [this](const ipc::TelemetrySnapshot& snap) {
            broadcastEvent(u"state_changed"_s, snap.toJson());
        });
        connect(m_daemon, &TunnelDaemon::telemetryUpdated, this, [this](const ipc::TelemetrySnapshot& snap) {
            broadcastEvent(u"telemetry"_s, snap.toJson());
        });
    }
}

DaemonIpcServer::~DaemonIpcServer() {
    stop();
}

std::expected<void, QString> DaemonIpcServer::start(const QString& socketPath) {
    stop();

    QFileInfo fi(socketPath);
    const QString parentDir = fi.absolutePath();
    if (!QDir().mkpath(parentDir)) {
        return std::unexpected(u"Failed to create socket directory %1"_s.arg(parentDir));
    }

    // Refuse symlink parent directory or symlink socket path, and NEVER chmod shared dirs like /tmp or /run
    struct stat dirSt {};
    const QByteArray parentBytes = QFile::encodeName(parentDir);
    if (::lstat(parentBytes.constData(), &dirSt) != 0 || !S_ISDIR(dirSt.st_mode)) {
        return std::unexpected(u"Socket directory %1 is not a real directory"_s.arg(parentDir));
    }
    if (!isSharedSystemDir(parentDir)) {
        (void)::chmod(parentBytes.constData(), ::geteuid() == 0 ? 0755 : 0700);
    }

    const QByteArray sockBytes = QFile::encodeName(socketPath);
    struct stat sockSt {};
    if (::lstat(sockBytes.constData(), &sockSt) == 0) {
        if (!S_ISSOCK(sockSt.st_mode)) {
            return std::unexpected(u"Refusing to remove non-socket path %1"_s.arg(socketPath));
        }
        ::unlink(sockBytes.constData());
    }

    // Check if dedicated 'lethe' group exists for strict 0660 group access; otherwise allow local users
    // to connect while authorizePeer() enforces SO_PEERCRED (wheel/sudo/active local session only).
    gid_t letheGid = static_cast<gid_t>(-1);
    if (::geteuid() == 0) {
        if (struct group* gr = ::getgrnam("lethe")) {
            letheGid = gr->gr_gid;
        }
    }

    const bool restrictToLetheGroup = (::geteuid() == 0 && letheGid != static_cast<gid_t>(-1));
    // Keep NoOptions so Qt doesn't clash with our atomic umask around bind():
    //   - unprivileged user daemon: umask 0177 -> 0600
    //   - root with 'lethe' group:  umask 0117 -> 0660 (+ lchown root:lethe)
    //   - root without group:       umask 0111 -> 0666 (enforced via SO_PEERCRED)
    m_server.setSocketOptions(QLocalServer::NoOptions);

    // Apply umask atomically around listen() instead of racy post-bind path chmod
    const mode_t desiredUmask = (::geteuid() == 0)
        ? (restrictToLetheGroup ? 0117 : 0111)
        : 0177;
    const mode_t oldUmask = ::umask(desiredUmask);
    const bool listened = m_server.listen(socketPath);
    ::umask(oldUmask);

    if (!listened) {
        return std::unexpected(u"Failed to bind daemon socket %1: %2"_s.arg(socketPath, m_server.errorString()));
    }

    if (restrictToLetheGroup) {
        (void)::lchown(sockBytes.constData(), 0, letheGid);
    }

    m_socketPath = socketPath;
    log::info(u"IPC"_s, u"Daemon listening on %1"_s.arg(socketPath));
    return {};
}

void DaemonIpcServer::stop() {
    const auto clients = m_buffers.keys();
    m_buffers.clear();
    m_peerUids.clear();
    for (QLocalSocket* client : clients) {
        if (client) {
            client->disconnect(this);
            client->abort();
            client->deleteLater();
        }
    }

    if (m_server.isListening()) {
        m_server.close();
    }
    if (!m_socketPath.isEmpty()) {
        QFile::remove(m_socketPath);
        m_socketPath.clear();
    }
}

std::optional<uint32_t> DaemonIpcServer::authorizePeer(QLocalSocket* socket) const {
    const auto fd = static_cast<int>(socket->socketDescriptor());
    if (fd < 0) {
        return std::nullopt;
    }
    ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) {
        return std::nullopt;
    }

    // In unprivileged / embedded user mode, allow ONLY the exact same UID
    if (::geteuid() != 0) {
        if (cred.uid == ::getuid()) {
            return static_cast<uint32_t>(cred.uid);
        }
        return std::nullopt;
    }

    // In privileged system daemon mode, require root, admin/lethe group membership, or active local user session
    if (cred.uid == 0 || userInPrivilegedGroup(cred.uid, cred.gid) || hasActiveLocalDesktopSession(cred.uid)) {
        return static_cast<uint32_t>(cred.uid);
    }
    return std::nullopt;
}

void DaemonIpcServer::onNewConnection() {
    while (QLocalSocket* client = m_server.nextPendingConnection()) {
        if (m_buffers.size() >= kMaxConcurrentClients) {
            log::warning(u"IPC"_s, u"Rejected IPC client: max concurrent connections reached"_s);
            client->abort();
            client->deleteLater();
            continue;
        }
        const auto uid = authorizePeer(client);
        if (!uid.has_value()) {
            log::warning(u"IPC"_s, u"Rejected unauthorized IPC peer connection (SO_PEERCRED denied)"_s);
            client->abort();
            client->deleteLater();
            continue;
        }
        m_buffers.insert(client, {});
        m_peerUids.insert(client, *uid);
        connect(client, &QLocalSocket::readyRead, this, &DaemonIpcServer::onClientReadyRead);
        connect(client, &QLocalSocket::disconnected, this, &DaemonIpcServer::onClientDisconnected);
    }
}

void DaemonIpcServer::onClientReadyRead() {
    auto* client = qobject_cast<QLocalSocket*>(sender());
    if (!client || !m_buffers.contains(client)) {
        return;
    }

    QPointer<QLocalSocket> guard(client);

    QByteArray& initialBuf = m_buffers[client];
    initialBuf.append(client->readAll());
    if (initialBuf.size() > kMaxClientReadBufferBytes) {
        log::warning(u"IPC"_s, u"Aborting IPC client exceeding 4 MiB frame buffer"_s);
        m_buffers.remove(client);
        m_peerUids.remove(client);
        client->abort();
        client->deleteLater();
        return;
    }

    // Extract complete lines in O(N) using cursor offset before dispatching commands
    QList<QByteArray> lines;
    qsizetype pos = 0;
    while (pos < initialBuf.size()) {
        const qsizetype nl = initialBuf.indexOf('\n', pos);
        if (nl < 0) {
            break;
        }
        const QByteArray line = initialBuf.mid(pos, nl - pos).trimmed();
        pos = nl + 1;
        if (!line.isEmpty()) {
            lines.append(line);
        }
    }
    if (pos > 0) {
        initialBuf.remove(0, pos);
    }

    for (const QByteArray& line : lines) {
        if (!guard || !m_buffers.contains(client)) {
            break;
        }
        auto parsed = ipc::decodeFrame(line);
        if (!parsed) {
            sendJson(client, QJsonObject{{u"ok"_s, false}, {u"error"_s, parsed.error()}});
            continue;
        }
        handleCommand(client, *parsed);
    }
}

void DaemonIpcServer::onClientDisconnected() {
    auto* client = qobject_cast<QLocalSocket*>(sender());
    if (!client) {
        return;
    }
    m_buffers.remove(client);
    m_peerUids.remove(client);
    client->deleteLater();
}

void DaemonIpcServer::sendJson(QLocalSocket* client, const QJsonObject& msg) {
    if (!client || client->state() != QLocalSocket::ConnectedState) {
        return;
    }
    if (client->bytesToWrite() > kAbortClientWriteQueueBytes) {
        log::warning(u"IPC"_s, u"Aborting unresponsive IPC client (write queue > 1 MiB)"_s);
        m_buffers.remove(client);
        m_peerUids.remove(client);
        client->abort();
        client->deleteLater();
        return;
    }
    client->write(ipc::encodeFrame(msg));
    client->flush();
}

void DaemonIpcServer::broadcastEvent(const QString& eventName, const QJsonObject& payload) {
    const QJsonObject frame{
        {u"event"_s, eventName},
        {u"data"_s, payload},
    };
    const QByteArray bytes = ipc::encodeFrame(frame);
    const bool droppable = (eventName == u"telemetry"_s);
    const auto clients = m_buffers.keys();
    for (QLocalSocket* client : clients) {
        QPointer<QLocalSocket> guard(client);
        if (!guard || !m_buffers.contains(client) || guard->state() != QLocalSocket::ConnectedState) {
            continue;
        }
        const qint64 queued = guard->bytesToWrite();
        if (queued > kAbortClientWriteQueueBytes) {
            log::warning(u"IPC"_s, u"Aborting stalled IPC client during broadcast"_s);
            m_buffers.remove(client);
            m_peerUids.remove(client);
            guard->abort();
            guard->deleteLater();
            continue;
        }
        if (droppable && queued > kDropTelemetryWriteQueueBytes) {
            continue;
        }
        guard->write(bytes);
        guard->flush();
    }
}

void DaemonIpcServer::handleCommand(QLocalSocket* client, const QJsonObject& msg) {
    const QString id = msg.value(u"id"_s).toString();
    const QString cmd = msg.value(u"cmd"_s).toString();
    const QJsonObject params = msg.value(u"params"_s).toObject();
    const std::optional<uint32_t> peerUid = m_peerUids.contains(client)
        ? std::optional<uint32_t>(m_peerUids.value(client))
        : std::nullopt;

    auto replyOk = [&](const QJsonObject& data = {}) {
        sendJson(client, QJsonObject{
            {u"id"_s, id},
            {u"ok"_s, true},
            {u"data"_s, data},
        });
    };
    auto replyErr = [&](const QString& err) {
        sendJson(client, QJsonObject{
            {u"id"_s, id},
            {u"ok"_s, false},
            {u"error"_s, err},
        });
    };

    if (!m_daemon) {
        replyErr(u"Daemon engine unavailable"_s);
        return;
    }

    if (cmd == u"ping"_s) {
        replyOk(QJsonObject{
            {u"version"_s, QString::fromLatin1(LETHE_VERSION_STR)},
            {u"privileged"_s, ::geteuid() == 0},
        });
    } else if (cmd == u"status"_s) {
        replyOk(m_daemon->currentTelemetry().toJson());
    } else if (cmd == u"doctor"_s) {
        replyOk(m_daemon->runDoctor().toJson());
    } else if (cmd == u"activate"_s) {
        const auto req = ipc::ActivateRequest::fromJson(params);
        if (auto res = m_daemon->activate(req, peerUid); !res) {
            replyErr(res.error());
        } else {
            replyOk(m_daemon->currentTelemetry().toJson());
        }
    } else if (cmd == u"deactivate"_s) {
        if (auto res = m_daemon->deactivate(); !res) {
            replyErr(res.error());
        } else {
            replyOk(m_daemon->currentTelemetry().toJson());
        }
    } else if (cmd == u"set_killswitch"_s) {
        const auto policy = ipc::KillSwitchPolicy::fromJson(params);
        if (auto res = m_daemon->updateKillSwitch(policy); !res) {
            replyErr(res.error());
        } else {
            replyOk(m_daemon->currentTelemetry().toJson());
        }
    } else if (cmd == u"update_split_tunnel"_s) {
        const auto policy = ipc::SplitTunnelPolicy::fromJson(params);
        if (auto res = m_daemon->updateSplitTunnel(policy, peerUid); !res) {
            replyErr(res.error());
        } else {
            replyOk(m_daemon->currentTelemetry().toJson());
        }
    } else if (cmd == u"logs"_s) {
        replyOk(QJsonObject{{u"text"_s, log::Logger::instance().exportFormatted()}});
    } else if (cmd == u"clear_logs"_s) {
        log::Logger::instance().clear();
        replyOk();
    } else {
        replyErr(u"Unknown command '%1'"_s.arg(cmd));
    }
}

} // namespace lethe::daemon
