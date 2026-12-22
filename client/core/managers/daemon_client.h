#pragma once

#include "common/ipc/ipc_protocol.h"

#include <QHash>
#include <QJsonObject>
#include <QLocalSocket>
#include <QObject>
#include <QString>

#include <expected>
#include <functional>

namespace lethe::core {

class DaemonClient final : public QObject {
    Q_OBJECT

public:
    using ReplyCallback = std::function<void(std::expected<QJsonObject, QString>)>;

    explicit DaemonClient(QObject* parent = nullptr);
    ~DaemonClient() override;

    bool connectToSocket(const QString& socketPath, int timeoutMs = 1500);
    bool connectAuto(int timeoutMs = 1000);
    void disconnectFromDaemon();

    bool isConnected() const;
    QString connectedSocketPath() const { return m_socketPath; }

    void sendCommandAsync(const QString& cmd, const QJsonObject& params, ReplyCallback callback);
    std::expected<QJsonObject, QString> sendCommandSync(
        const QString& cmd,
        const QJsonObject& params = {},
        int timeoutMs = 5000);

signals:
    void connectionChanged(bool connected);
    void stateEventReceived(const lethe::ipc::TelemetrySnapshot& snapshot);
    void telemetryEventReceived(const lethe::ipc::TelemetrySnapshot& snapshot);

private slots:
    void onReadyRead();
    void onDisconnected();

private:
    QLocalSocket m_socket;
    QString m_socketPath;
    QByteArray m_readBuffer;
    quint64 m_nextRequestId = 1;
    QHash<QString, ReplyCallback> m_pending;
};

} // namespace lethe::core
