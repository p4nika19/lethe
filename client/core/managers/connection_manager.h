#pragma once

#include "client/core/managers/daemon_client.h"
#include "client/core/managers/profile_manager.h"
#include "client/core/models/app_settings.h"
#include "common/ipc/ipc_protocol.h"

#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include <functional>

namespace lethe::core {

struct TrafficSample {
    qint64 timestampMs = 0;
    double rxBytesPerSec = 0.0;
    double txBytesPerSec = 0.0;
};

class ConnectionManager final : public QObject {
    Q_OBJECT

public:
    ConnectionManager(
        DaemonClient* daemonClient,
        ProfileManager* profileManager,
        AppSettings* settings,
        QObject* parent = nullptr);

    void connectProfile(const QString& profileId);
    void disconnectTunnel();
    void toggleConnection(const QString& profileId);
    void syncKillSwitch();
    void syncSplitTunnel();
    void refreshStatus();

    const ipc::TelemetrySnapshot& telemetry() const { return m_snapshot; }
    const QVector<TrafficSample>& trafficHistory() const { return m_history; }
    double peakRxBytesPerSec() const { return m_peakRx; }
    double peakTxBytesPerSec() const { return m_peakTx; }
    bool isConnectedOrBusy() const;

signals:
    void telemetryChanged(const lethe::ipc::TelemetrySnapshot& snapshot);
    void connectionStateChanged(const lethe::ipc::TelemetrySnapshot& snapshot);
    void trafficHistoryUpdated();
    void errorOccurred(const QString& message);

private slots:
    void onDaemonStateEvent(const lethe::ipc::TelemetrySnapshot& snap);
    void onDaemonTelemetryEvent(const lethe::ipc::TelemetrySnapshot& snap);
    void onWatchdogTick();
    void onReconnectTimer();

private:
    void startConnect(const QString& profileId, bool fromReconnect);
    void dispatchActivate(const TunnelProfile& profile, const QStringList& resolvedDomainIps);
    void resolveSplitDomainsAsync(
        const QStringList& domains,
        int timeoutMs,
        std::function<void(QStringList)> callback);
    void applySnapshot(const ipc::TelemetrySnapshot& snap);
    void emitErrorOnce(const QString& message);
    void triggerWatchdogReconnect();
    void scheduleReconnectOrFailover();
    QString pickFailoverProfileId(const QString& failedId) const;

    static constexpr int kHistoryCapacity = 90;

    DaemonClient* m_daemon = nullptr;
    ProfileManager* m_profiles = nullptr;
    AppSettings* m_settings = nullptr;

    ipc::TelemetrySnapshot m_snapshot;
    QVector<TrafficSample> m_history;
    double m_peakRx = 0.0;
    double m_peakTx = 0.0;
    quint64 m_lastRecordedRx = 0;
    quint64 m_lastRecordedTx = 0;

    QString m_targetProfileId;
    bool m_userRequestedDisconnect = false;
    bool m_clientReconnecting = false;
    int m_reconnectAttempts = 0;
    qint64 m_handshakingSinceMs = 0;
    quint64 m_connectGen = 0;
    quint64 m_splitSyncGen = 0;
    QSet<QString> m_failedFailoverIds;
    QString m_lastEmittedError;
    qint64 m_lastEmittedErrorMs = 0;

    QTimer m_watchdogTimer;
    QTimer m_reconnectTimer;
};

} // namespace lethe::core
