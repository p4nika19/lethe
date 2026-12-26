#include "client/core/managers/daemon_client.h"

#include "common/logging/logger.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QList>
#include <QPointer>
#include <QTimer>

namespace lethe::core {

using namespace Qt::StringLiterals;

DaemonClient::DaemonClient(QObject* parent)
    : QObject(parent),
      m_socket(std::make_unique<QLocalSocket>()) {
    attachSocketSignals();
}

DaemonClient::~DaemonClient() {
    // Do not invoke user callbacks during destruction (callers may already be tearing down)
    m_socketPath.clear();
    m_pending.clear();
    m_readBuffer.clear();
    if (m_socket) {
        m_socket->disconnect(this);
        if (m_socket->state() != QLocalSocket::UnconnectedState) {
            m_socket->abort();
        }
    }
}

void DaemonClient::attachSocketSignals() {
    if (!m_socket) {
        return;
    }
    connect(m_socket.get(), &QLocalSocket::readyRead, this, &DaemonClient::onReadyRead);
    connect(m_socket.get(), &QLocalSocket::disconnected, this, &DaemonClient::onDisconnected);
}

bool DaemonClient::connectToSocket(const QString& socketPath, int timeoutMs) {
    disconnectFromDaemon();
    if (!m_socket) {
        m_socket = std::make_unique<QLocalSocket>();
        attachSocketSignals();
    }
    m_socket->connectToServer(socketPath);
    if (!m_socket->waitForConnected(timeoutMs)) {
        return false;
    }
    m_socketPath = socketPath;
    log::info(u"IPC"_s, u"Connected to lethed at %1"_s.arg(socketPath));
    emit connectionChanged(true);
    return true;
}

bool DaemonClient::trySwitchSocket(const QString& socketPath, int timeoutMs) {
    if (isConnected() && m_socketPath == socketPath) {
        return true;
    }

    auto probe = std::make_unique<QLocalSocket>();
    probe->connectToServer(socketPath);
    if (!probe->waitForConnected(timeoutMs)) {
        return false;
    }

    auto pending = std::move(m_pending);
    m_pending.clear();
    m_readBuffer.clear();

    if (m_socket) {
        m_socket->disconnect(this);
        if (m_socket->state() != QLocalSocket::UnconnectedState) {
            m_socket->abort();
        }
        if (QCoreApplication::instance()) {
            m_socket.release()->deleteLater();
        } else {
            m_socket.reset();
        }
    }

    m_socket = std::move(probe);
    attachSocketSignals();
    m_socketPath = socketPath;

    QPointer<DaemonClient> guard(this);
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        if (it.value()) {
            it.value()(std::unexpected(u"Switched daemon socket"_s));
        }
        if (!guard) {
            return false;
        }
    }

    log::info(u"IPC"_s, u"Connected to lethed at %1"_s.arg(socketPath));
    emit connectionChanged(true);
    if (guard && m_socket && m_socket->bytesAvailable() > 0) {
        onReadyRead();
    }
    return guard && isConnected();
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
    m_socketPath.clear();
    auto pending = std::move(m_pending);
    m_pending.clear();
    m_readBuffer.clear();
    if (m_socket && m_socket->state() != QLocalSocket::UnconnectedState) {
        m_socket->abort();
    }
    QPointer<DaemonClient> guard(this);
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        if (it.value()) {
            it.value()(std::unexpected(u"Disconnected from daemon"_s));
        }
        if (!guard) {
            return;
        }
    }
}

void DaemonClient::closeSilently() {
    m_socketPath.clear();
    m_pending.clear();
    m_readBuffer.clear();
    if (m_socket) {
        m_socket->disconnect(this);
        if (m_socket->state() != QLocalSocket::UnconnectedState) {
            m_socket->abort();
        }
        attachSocketSignals();
    }
}

bool DaemonClient::isConnected() const {
    return m_socket && m_socket->state() == QLocalSocket::ConnectedState;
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
    const QByteArray payload = ipc::encodeFrame(frame);
    if (m_socket->write(payload) < 0) {
        const QString err = u"Failed to write IPC frame: %1"_s.arg(m_socket->errorString());
        if (auto it = m_pending.find(reqId); it != m_pending.end()) {
            auto cb = std::move(it.value());
            m_pending.erase(it);
            if (cb) {
                cb(std::unexpected(err));
            }
        }
        return;
    }
    m_socket->flush();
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
    const auto destroyedConn = connect(this, &QObject::destroyed, &state->loop, [state] {
        if (!state->done) {
            state->result = std::unexpected(u"DaemonClient destroyed during IPC request"_s);
            state->done = true;
        }
        state->timer.stop();
        if (state->loop.isRunning()) {
            state->loop.quit();
        }
    });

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
    const QByteArray payload = ipc::encodeFrame(frame);
    if (m_socket->write(payload) < 0) {
        disconnect(destroyedConn);
        m_pending.remove(reqId);
        return std::unexpected(u"Failed to write IPC frame: %1"_s.arg(m_socket->errorString()));
    }
    m_socket->flush();

    QPointer<DaemonClient> guard(this);
    if (!state->done) {
        state->timer.start(timeoutMs);
        state->loop.exec();
    }
    if (guard) {
        disconnect(destroyedConn);
        guard->m_pending.remove(reqId);
    }
    return state->result;
}

void DaemonClient::onReadyRead() {
    if (!m_socket) {
        return;
    }

    m_readBuffer.append(m_socket->readAll());
    if (m_readBuffer.size() > kMaxReadBufferBytes) {
        log::error(u"IPC"_s, u"Daemon IPC read buffer exceeded 4 MiB limit; disconnecting"_s);
        disconnectFromDaemon();
        return;
    }

    QList<QByteArray> lines;
    qsizetype pos = 0;
    while (true) {
        const qsizetype nl = m_readBuffer.indexOf('\n', pos);
        if (nl < 0) {
            break;
        }
        lines.append(m_readBuffer.mid(pos, nl - pos));
        pos = nl + 1;
    }
    if (pos > 0) {
        m_readBuffer.remove(0, pos);
    }

    QPointer<DaemonClient> guard(this);
    const QLocalSocket* originSocket = m_socket.get();
    for (const QByteArray& line : lines) {
        if (!guard || !isConnected() || m_socket.get() != originSocket) {
            break;
        }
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
            if (!guard || !isConnected() || m_socket.get() != originSocket) {
                break;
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
        if (!guard || !isConnected() || m_socket.get() != originSocket) {
            break;
        }
    }
}

void DaemonClient::onDisconnected() {
    m_socketPath.clear();
    m_readBuffer.clear();
    auto pending = std::move(m_pending);
    m_pending.clear();

    QPointer<DaemonClient> guard(this);
    for (auto it = pending.begin(); it != pending.end(); ++it) {
        if (it.value()) {
            it.value()(std::unexpected(u"Daemon connection lost"_s));
        }
        if (!guard) {
            return;
        }
    }
    emit connectionChanged(false);
}

} // namespace lethe::core
