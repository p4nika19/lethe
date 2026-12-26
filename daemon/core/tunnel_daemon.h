#pragma once

#include "common/ipc/ipc_protocol.h"
#include "daemon/backend/tunnel_backend.h"
#include "daemon/network/dns_manager.h"
#include "daemon/network/firewall_manager.h"
#include "daemon/network/netlink_route_manager.h"
#include "daemon/network/process_bypass_manager.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QTimer>

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>

namespace lethe::daemon {

class TunnelDaemon final : public QObject {
    Q_OBJECT

public:
    explicit TunnelDaemon(QObject* parent = nullptr);
    ~TunnelDaemon() override;

    void recoverFromPreviousCrash();

    std::expected<void, QString> activate(
        const ipc::ActivateRequest& request,
        std::optional<uint32_t> ownerUid = std::nullopt);
    std::expected<void, QString> deactivate(bool switchingProfile = false);
    std::expected<void, QString> updateKillSwitch(const ipc::KillSwitchPolicy& policy);
    std::expected<void, QString> updateSplitTunnel(
        const ipc::SplitTunnelPolicy& policy,
        std::optional<uint32_t> ownerUid = std::nullopt);

    ipc::TelemetrySnapshot currentTelemetry() const;
    ipc::DoctorReport runDoctor() const;

signals:
    void stateChanged(const lethe::ipc::TelemetrySnapshot& snapshot);
    void telemetryUpdated(const lethe::ipc::TelemetrySnapshot& snapshot);

private slots:
    void pollBackend();

private:
    std::expected<QString, QString> resolveEndpointHost(const QString& host) const;
    QStringList computeTunnelAllowedIps(const ipc::ActivateRequest& req) const;
    QStringList computeIncludedCidrs(const ipc::ActivateRequest& req) const;
    QStringList computeExcludedCidrs(const ipc::ActivateRequest& req, const QString& endpointIp) const;
    bool activeTunnelHasIpv6() const;
    FirewallContext buildFirewallContext(bool connected) const;
    std::expected<void, QString> applyRoutingAndSplit(int ifIndex);
    void wipeStoredSecrets();
    void setState(ipc::TunnelState state, const QString& err = {});

    std::unique_ptr<ITunnelBackend> m_backend;
    NetlinkRouteManager m_routes;
    DnsManager m_dns;
    FirewallManager m_firewall;
    ProcessBypassManager m_processBypass;

    ipc::ActivateRequest m_activeRequest;
    ipc::KillSwitchPolicy m_killSwitchPolicy;
    ipc::TelemetrySnapshot m_snapshot;
    QString m_resolvedEndpointIp;
    mutable QHash<QString, QString> m_endpointIpCache;
    std::optional<uint32_t> m_ownerUid;
    int m_activeIfIndex = 0;
    bool m_usingSimulation = false;

    QTimer m_pollTimer;
    QElapsedTimer m_rateTimer;
    QElapsedTimer m_handshakeWaitTimer;
    quint64 m_lastRxBytes = 0;
    quint64 m_lastTxBytes = 0;
};

} // namespace lethe::daemon
