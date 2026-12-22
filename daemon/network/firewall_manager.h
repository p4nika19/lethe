#pragma once

#include "common/ipc/ipc_protocol.h"

#include <QString>
#include <QStringList>

#include <cstdint>
#include <expected>

namespace lethe::daemon {

struct FirewallContext {
    QString tunnelInterface;
    QString endpointIp;
    uint16_t endpointPort = 0;
    QStringList dnsServers;
    QStringList excludedCidrs;
    QStringList includedCidrs;
    QStringList appCgroups;
    ipc::SplitTunnelMode splitMode = ipc::SplitTunnelMode::AllTraffic;
    bool bypassLan = true;
    bool hasProcessSplitCgroup = false;
    bool tunnelHasIpv6 = false;
    bool tunnelConnected = false;
};

class FirewallManager {
public:
    FirewallManager() = default;
    ~FirewallManager();

    static bool isNftAvailable();
    static bool isIptablesAvailable();

    static QString buildNftRuleset(const ipc::KillSwitchPolicy& policy, const FirewallContext& ctx);
    static QString buildSplitRuleset(const FirewallContext& ctx);

    std::expected<void, QString> apply(
        const ipc::KillSwitchPolicy& policy,
        const FirewallContext& ctx);

    std::expected<void, QString> applyAppSplit(const FirewallContext& ctx);
    std::expected<void, QString> teardownAppSplit();
    std::expected<void, QString> teardown();

    bool isArmed() const { return m_armed; }

private:
    static QString buildGuardRuleset(const ipc::KillSwitchPolicy& policy, const FirewallContext& ctx);
    static std::expected<void, QString> runNft(const QString& script);

    bool m_armed = false;
    bool m_splitArmed = false;
};

} // namespace lethe::daemon
