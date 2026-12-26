#pragma once

#include "daemon/core/tunnel_daemon.h"

#include <QHash>
#include <QLocalServer>
#include <QLocalSocket>
#include <QObject>
#include <QString>

#include <cstdint>
#include <expected>
#include <optional>

namespace lethe::daemon {

class DaemonIpcServer final : public QObject {
    Q_OBJECT

public:
    explicit DaemonIpcServer(TunnelDaemon* daemon, QObject* parent = nullptr);
    ~DaemonIpcServer() override;

    std::expected<void, QString> start(const QString& socketPath);
    void stop();
    QString socketPath() const { return m_socketPath; }

private slots:
    void onNewConnection();
    void onClientReadyRead();
    void onClientDisconnected();

private:
    void handleCommand(QLocalSocket* client, const QJsonObject& msg);
    void sendJson(QLocalSocket* client, const QJsonObject& msg);
    void broadcastEvent(const QString& eventName, const QJsonObject& payload);
    std::optional<uint32_t> authorizePeer(QLocalSocket* socket) const;

    TunnelDaemon* m_daemon = nullptr;
    QLocalServer m_server;
    QString m_socketPath;
    QHash<QLocalSocket*, QByteArray> m_buffers;
    QHash<QLocalSocket*, uint32_t> m_peerUids;
};

} // namespace lethe::daemon
