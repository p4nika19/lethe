#include "daemon/ipc/daemon_ipc_server.h"

#include "common/ipc/ipc_protocol.h"
#include "common/logging/logger.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>

#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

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
    QDir().mkpath(fi.absolutePath());
    if (::geteuid() == 0) {
        ::chmod(fi.absolutePath().toUtf8().constData(), 0755);
    }
    QLocalServer::removeServer(socketPath);
    QFile::remove(socketPath);

    if (::geteuid() == 0) {
        m_server.setSocketOptions(QLocalServer::WorldAccessOption);
    } else {
        m_server.setSocketOptions(QLocalServer::UserAccessOption);
    }

    if (!m_server.listen(socketPath)) {
        return std::unexpected(u"Failed to bind daemon socket %1: %2"_s.arg(socketPath, m_server.errorString()));
    }

    if (::geteuid() == 0) {
        ::chmod(socketPath.toUtf8().constData(), 0666);
    }

    m_socketPath = socketPath;
    log::info(u"IPC"_s, u"Daemon listening on %1"_s.arg(socketPath));
    return {};
}

void DaemonIpcServer::stop() {
    const auto clients = m_buffers.keys();
    m_buffers.clear();
    for (QLocalSocket* client : clients) {
        if (client) {
            client->disconnect(this);
            client->disconnectFromServer();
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

bool DaemonIpcServer::authorizePeer(QLocalSocket* socket) const {
    const auto fd = static_cast<int>(socket->socketDescriptor());
    if (fd < 0) {
        return false;
    }
    ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) {
        return false;
    }
    // In user mode, allow only same UID. In system daemon mode, allow root or local interactive UIDs.
    if (::geteuid() != 0) {
        return cred.uid == ::getuid();
    }
    return true;
}

void DaemonIpcServer::onNewConnection() {
    while (QLocalSocket* client = m_server.nextPendingConnection()) {
        if (!authorizePeer(client)) {
            log::warning(u"IPC"_s, u"Rejected unauthorized peer connection"_s);
            client->disconnectFromServer();
            client->deleteLater();
            continue;
        }
        m_buffers.insert(client, {});
        connect(client, &QLocalSocket::readyRead, this, &DaemonIpcServer::onClientReadyRead);
        connect(client, &QLocalSocket::disconnected, this, &DaemonIpcServer::onClientDisconnected);
    }
}

void DaemonIpcServer::onClientReadyRead() {
    auto* client = qobject_cast<QLocalSocket*>(sender());
    if (!client || !m_buffers.contains(client)) {
        return;
    }

    constexpr qsizetype kMaxClientBufferBytes = 4 * 1024 * 1024;
    QPointer<QLocalSocket> guard(client);

    QByteArray& initialBuf = m_buffers[client];
    initialBuf.append(client->readAll());
    if (initialBuf.size() > kMaxClientBufferBytes) {
        log::warning(u"IPC"_s, u"Disconnecting IPC client exceeding 4 MiB frame buffer"_s);
        client->disconnectFromServer();
        return;
    }

    while (guard && m_buffers.contains(client)) {
        auto it = m_buffers.find(client);
        const qsizetype nl = it->indexOf('\n');
        if (nl < 0) {
            break;
        }
        const QByteArray line = it->left(nl);
        it->remove(0, nl + 1);
        if (line.trimmed().isEmpty()) {
            continue;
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
    client->deleteLater();
}

void DaemonIpcServer::sendJson(QLocalSocket* client, const QJsonObject& msg) {
    if (!client || client->state() != QLocalSocket::ConnectedState) {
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
    const auto clients = m_buffers.keys();
    for (QLocalSocket* client : clients) {
        QPointer<QLocalSocket> guard(client);
        if (guard && m_buffers.contains(client) && guard->state() == QLocalSocket::ConnectedState) {
            guard->write(bytes);
            guard->flush();
        }
    }
}

void DaemonIpcServer::handleCommand(QLocalSocket* client, const QJsonObject& msg) {
    const QString id = msg.value(u"id"_s).toString();
    const QString cmd = msg.value(u"cmd"_s).toString();
    const QJsonObject params = msg.value(u"params"_s).toObject();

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
        if (auto res = m_daemon->activate(req); !res) {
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
        if (auto res = m_daemon->updateSplitTunnel(policy); !res) {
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
