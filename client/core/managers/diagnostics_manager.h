#pragma once

#include "client/core/managers/daemon_client.h"
#include "client/core/managers/profile_manager.h"
#include "common/ipc/ipc_protocol.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QString>
#include <QThreadPool>

#include <atomic>
#include <memory>

namespace lethe::core {

struct NetworkProbeResult {
    QString publicIpv4;
    QString publicIpv6;
    QString ispOrOrg;
    bool dnsResolvedOk = false;
    int dnsLatencyMs = -1;
    QString error;
};

class DiagnosticsManager final : public QObject {
    Q_OBJECT

public:
    DiagnosticsManager(
        DaemonClient* daemonClient,
        ProfileManager* profileManager,
        QObject* parent = nullptr);
    ~DiagnosticsManager() override;

    static int parsePingOutputMs(const QString& output);
    static int probeHostLatencyMs(const QString& host, uint16_t port);

    void runEnvironmentDoctor();
    void benchmarkAllProfiles();
    void probeProfileLatency(const QString& profileId);
    void checkPublicIpAndDns();

    bool isBenchmarkRunning() const { return m_benchmarkRunning; }
    int benchmarkCompleted() const { return m_benchmarkCompleted; }
    int benchmarkTotal() const { return m_benchmarkTotal; }

    const ipc::DoctorReport& lastDoctorReport() const { return m_lastDoctor; }
    const NetworkProbeResult& lastNetworkProbe() const { return m_lastNetProbe; }

signals:
    void doctorReportReady(const lethe::ipc::DoctorReport& report);
    void profilePingUpdated(const QString& profileId, int latencyMs);
    void benchmarkProgress(int completed, int total);
    void benchmarkFinished(int reachableCount, int totalCount);
    void networkProbeReady(const lethe::core::NetworkProbeResult& result);

private:
    DaemonClient* m_daemon = nullptr;
    ProfileManager* m_profiles = nullptr;
    QNetworkAccessManager m_nam;
    QThreadPool m_pingPool;
    std::shared_ptr<std::atomic<bool>> m_cancelled = std::make_shared<std::atomic<bool>>(false);
    QSet<QString> m_inFlightPings;
    bool m_benchmarkRunning = false;
    int m_benchmarkCompleted = 0;
    int m_benchmarkTotal = 0;
    int m_probePendingCount = 0;
    ipc::DoctorReport m_lastDoctor;
    NetworkProbeResult m_lastNetProbe;
};

} // namespace lethe::core
