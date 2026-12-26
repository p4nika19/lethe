#pragma once

#include "common/ipc/ipc_protocol.h"
#include "common/network/cidr.h"

#include <QHostAddress>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <expected>
#include <optional>

namespace lethe::daemon {

struct PhysicalGateway {
    QHostAddress gateway; // May be null for on-link / PPPoE / WWAN point-to-point default routes
    int ifIndex = 0;
    QString ifName;
};

struct InstalledRoute {
    net::IpPrefix prefix;
    std::optional<QHostAddress> gateway;
    int ifIndex = 0;
    uint32_t priority = 0;
    uint32_t tableId = 254; // RT_TABLE_MAIN
    uint8_t routeType = 1;  // RTN_UNICAST
};

struct InstalledRule {
    uint8_t family = 2; // AF_INET
    uint32_t priority = 0;
    uint32_t tableId = 0;
    std::optional<uint32_t> fwmark;
    std::optional<uint32_t> fwmask;
    bool invert = false;
    std::optional<uint32_t> suppressPrefixLen;
    std::optional<net::IpPrefix> dstPrefix;
};

struct PolicyRoutingConfig {
    int tunnelIfIndex = 0;
    QString tunnelIfName;
    ipc::SplitTunnelMode mode = ipc::SplitTunnelMode::AllTraffic;
    QStringList tunnelAllowedCidrs;
    QStringList includedCidrs;
    QStringList excludedCidrs;
    bool hasAppRules = false;
    bool bypassLan = true;
    bool blockIpv6Leaks = true;
    bool tunnelHasIpv6 = false;
};

class NetlinkRouteManager {
public:
    static constexpr uint32_t kBypassTableId = 200U;
    static constexpr uint32_t kTunnelTableId = 51820U;
    // Lower 16-bit mask preserves upper mark bits used by third-party tools (e.g. zapret 0x40000000)
    static constexpr uint32_t kFwmarkMask = 0x0000ffffU;
    static constexpr uint32_t kAppBypassMark = 0x00004c54U;
    static constexpr uint32_t kAppTunnelMark = 0x00004c55U;
    static constexpr uint32_t kTunnelTransportMark = 0x0000ca6cU;

    NetlinkRouteManager();
    ~NetlinkRouteManager();

    NetlinkRouteManager(const NetlinkRouteManager&) = delete;
    NetlinkRouteManager& operator=(const NetlinkRouteManager&) = delete;

    std::expected<int, QString> interfaceIndex(const QString& ifName) const;

    std::expected<void, QString> configureInterface(
        const QString& ifName,
        const QStringList& cidrAddresses,
        int mtu);

    std::expected<PhysicalGateway, QString> physicalDefaultGateway(
        net::IpFamily family,
        int excludeIfIndex = 0) const;

    std::expected<void, QString> setupPolicyRouting(const PolicyRoutingConfig& config);
    void cleanupStaleLetheRouting();

    void rollbackAllRoutes();

private:
    std::expected<void, QString> ensureSocket() const;
    std::expected<void, QString> addInterfaceAddress(int ifIndex, const net::IpPrefix& prefix);
    std::expected<void, QString> setLinkMtuAndUp(const QString& ifName, int mtu);
    std::expected<bool, QString> sendRouteChange(uint16_t nlmsgType, const InstalledRoute& route);
    std::expected<bool, QString> sendRuleChange(uint16_t nlmsgType, const InstalledRule& rule);
    std::expected<void, QString> installRouteTracked(const InstalledRoute& route);
    std::expected<void, QString> installRuleTracked(const InstalledRule& rule);
    void saveAndWriteSysctl(const QString& path, const QByteArray& value);
    void relaxStrictRpFilter(const QString& ifName);
    void restoreSavedSysctls();

    mutable int m_nlFd = -1;
    mutable uint32_t m_seq = 1;
    QList<InstalledRoute> m_installedRoutes;
    QList<InstalledRule> m_installedRules;
    QMap<QString, QByteArray> m_savedSysctls;
};

} // namespace lethe::daemon
