#include "client/core/managers/daemon_client.h"

#include "common/logging/logger.h"

#include <QEventLoop>
#include <QTimer>

namespace lethe::core {

using namespace Qt::StringLiterals;

DaemonClient::DaemonClient(QObject* parent) : QObject(parent) {
    connect(&m_socket, &QLocalSocket::readyRead, this, &DaemonClient::onReadyRead);
    connect(&m_socket, &QLocalSocket::disconnected, this, &DaemonClient::onDisconnected);
}

DaemonClient::~DaemonClient() {
    // Do not invoke user callbacks during destruction (callers may already be tearing down)
    m_pending.clear();
    m_readBuffer.clear();
    if (m_socket.state() != QLocalSocket::UnconnectedState) {
        m_socket.disconnect(this);
        m_socket.abort();
    }
}

bool DaemonClient::connectToSocket(const QString& socketPath, int timeoutMs) {
    disconnectFromDaemon();
    m_socket.connectToServer(socketPath);
    if (!m_socket.waitForConnected(timeoutMs)) {
        return false;
    }
    m_socketPath = socketPath;
    log::info(u"IPC"_s, u"Connected to lethed at %1"_s.arg(socketPath));
    emit connectionChanged(true);
    return true;
}

bool DaemonClient::connectAuto(int timeoutMs) {
    for (const QString& candidate : ipc::candidateSocketPaths()) {
        if (connectToSocket(candidate, timeoutMs)) {
            return true;
        }
    }
    return false;
}

void DaemonClient::disconnectFromDaemon() {
    auto pending = std::move(m_pending);
    m_pending.clear();
    m_readBuffer.clear();
    if (m_socket.state() != QLocalSocket::UnconnectedState) {
        m_socket.abort();
    }
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        if (it.value()) {
            it.value()(std::unexpected(u"Disconnected from daemon"_s));
        }
    }
}

bool DaemonClient::isConnected() const {
    return m_socket.state() == QLocalSocket::ConnectedState;
}

void DaemonClient::sendCommandAsync(
    const QString& cmd,
    const QJsonObject& params,
    ReplyCallback callback) {
    if (!isConnected()) {
        if (callback) {
            callback(std::unexpected(u"Not connected to lethed daemon"_s));
        }
        return;
    }

    const QString reqId = QString::number(m_nextRequestId++);
    if (callback) {
        m_pending.insert(reqId, std::move(callback));
    }

    const QJsonObject frame{
        {u"id"_s, reqId},
        {u"cmd"_s, cmd},
        {u"params"_s, params},
    };
    m_socket.write(ipc::encodeFrame(frame));
    m_socket.flush();
}

std::expected<QJsonObject, QString> DaemonClient::sendCommandSync(
    const QString& cmd,
    const QJsonObject& params,
    int timeoutMs) {
    if (!isConnected()) {
        return std::unexpected(u"Not connected to lethed daemon"_s);
    }

    struct SyncState {
        std::expected<QJsonObject, QString> result = std::unexpected(u"IPC request timed out"_s);
        bool done = false;
        QEventLoop loop;
        QTimer timer;
    };
    auto state = std::make_shared<SyncState>();
    state->timer.setSingleShot(true);
    connect(&state->timer, &QTimer::timeout, &state->loop, &QEventLoop::quit);

    const QString reqId = QString::number(m_nextRequestId++);
    m_pending.insert(reqId, [state](std::expected<QJsonObject, QString> reply) {
        state->result = std::move(reply);
        state->done = true;
        state->timer.stop();
        if (state->loop.isRunning()) {
            state->loop.quit();
        }
    });

    const QJsonObject frame{
        {u"id"_s, reqId},
        {u"cmd"_s, cmd},
        {u"params"_s, params},
    };
    m_socket.write(ipc::encodeFrame(frame));
    m_socket.flush();

    if (!state->done) {
        state->timer.start(timeoutMs);
        state->loop.exec();
    }
    m_pending.remove(reqId);
    return state->result;
}

void DaemonClient::onReadyRead() {
    m_readBuffer.append(m_socket.readAll());

    while (true) {
        const qsizetype nl = m_readBuffer.indexOf('\n');
        if (nl < 0) {
            break;
        }
        const QByteArray line = m_readBuffer.left(nl);
        m_readBuffer.remove(0, nl + 1);
        if (line.trimmed().isEmpty()) {
            continue;
        }

        auto parsed = ipc::decodeFrame(line);
        if (!parsed) {
            continue;
        }

        if (parsed->contains(u"event"_s)) {
            const QString ev = parsed->value(u"event"_s).toString();
            const auto snap = ipc::TelemetrySnapshot::fromJson(parsed->value(u"data"_s).toObject());
            if (ev == u"state_changed"_s) {
                emit stateEventReceived(snap);
            } else if (ev == u"telemetry"_s) {
                emit telemetryEventReceived(snap);
            }
            continue;
        }

        const QString id = parsed->value(u"id"_s).toString();
        auto it = m_pending.find(id);
        if (it == m_pending.end()) {
            continue;
        }
        auto cb = std::move(it.value());
        m_pending.erase(it);

        if (cb) {
            if (parsed->value(u"ok"_s).toBool(false)) {
                cb(parsed->value(u"data"_s).toObject());
            } else {
                cb(std::unexpected(parsed->value(u"error"_s).toString(u"Daemon command failed"_s)));
            }
        }
    }
}

void DaemonClient::onDisconnected() {
    m_socketPath.clear();
    auto pending = std::move(m_pending);
    m_pending.clear();
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        if (it.value()) {
            it.value()(std::unexpected(u"Daemon connection lost"_s));
        }
    }
    emit connectionChanged(false);
}

} // namespace lethe::core
