#include "daemon/network/firewall_manager.h"

#include "common/logging/logger.h"
#include "common/network/cidr.h"
#include "daemon/network/netlink_route_manager.h"
#include "daemon/network/process_bypass_manager.h"

#include <QHostAddress>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

namespace {

constexpr auto kNftGuardTable = "lethe_guard";
constexpr auto kNftSplitTable = "lethe_split";
constexpr auto kLegacyNftBypassTable = "lethe_bypass";

bool isSafeIfName(const QString& name) {
    static const QRegularExpression re(uR"(^[A-Za-z0-9_-]{1,15}$)"_s);
    return re.match(name).hasMatch();
}

QString sanitizeCgroupRelPath(const QString& raw) {
    QString s = raw.trimmed();
    while (s.startsWith(u'/')) {
        s.remove(0, 1);
    }
    while (s.endsWith(u'/')) {
        s.chop(1);
    }
    if (s.isEmpty() || s.contains(u"..")) {
        return {};
    }
    static const QRegularExpression re(uR"(^[A-Za-z0-9._/@:-]+$)"_s);
    if (!re.match(s).hasMatch()) {
        return {};
    }
    return s;
}

QString firstIpv4Address(const QStringList& list) {
    for (const QString& entry : list) {
        QHostAddress addr;
        const QString cleaned = entry.section(u'/', 0, 0).trimmed();
        if (addr.setAddress(cleaned) && addr.protocol() == QAbstractSocket::IPv4Protocol) {
            return addr.toString();
        }
    }
    return {};
}

bool hasActiveAppSplit(const FirewallContext& ctx) {
    if (!ctx.tunnelConnected || ctx.splitMode == ipc::SplitTunnelMode::AllTraffic) {
        return false;
    }
    return ctx.hasProcessSplitCgroup || !ctx.appCgroups.isEmpty();
}

} // namespace

FirewallManager::~FirewallManager() {
    if (m_splitArmed) {
        (void)teardownAppSplit();
    }
    if (m_armed) {
        (void)teardown();
    }
}

bool FirewallManager::isNftAvailable() {
    return !QStandardPaths::findExecutable(u"nft"_s).isEmpty();
}

bool FirewallManager::isIptablesAvailable() {
    return !QStandardPaths::findExecutable(u"iptables"_s).isEmpty();
}

QString FirewallManager::buildSplitRuleset(const FirewallContext& ctx) {
    QString s;
    s.reserve(2048);

    const bool includeMode = (ctx.splitMode == ipc::SplitTunnelMode::IncludeOnly);
    const uint32_t markVal = includeMode
        ? NetlinkRouteManager::kAppTunnelMark
        : NetlinkRouteManager::kAppBypassMark;
    const QString markHex = QString::number(markVal, 16);
    const QString maskHex = QString::number(NetlinkRouteManager::kFwmarkMask, 16);
    const QString keepUpperHex = QString::number(~NetlinkRouteManager::kFwmarkMask, 16);
    const QString cgName = QString::fromLatin1(ProcessBypassManager::kCgroupName);

    // Clean up legacy table name if present
    s += u"table inet %1\n"_s.arg(QString::fromLatin1(kLegacyNftBypassTable));
    s += u"delete table inet %1\n"_s.arg(QString::fromLatin1(kLegacyNftBypassTable));

    s += u"table inet %1\n"_s.arg(QString::fromLatin1(kNftSplitTable));
    s += u"delete table inet %1\n"_s.arg(QString::fromLatin1(kNftSplitTable));
    s += u"table inet %1 {\n"_s.arg(QString::fromLatin1(kNftSplitTable));

    s += u"    chain route_split {\n"_s;
    s += u"        type route hook output priority mangle; policy accept;\n"_s;
    s += u"        oifname \"lo\" return\n"_s;

    // Never re-mark VPN transport packets or traffic to the VPN endpoint itself
    s += u"        meta mark & 0x%1 == 0x%2 return\n"_s
             .arg(maskHex)
             .arg(NetlinkRouteManager::kTunnelTransportMark, 0, 16);
    if (!ctx.endpointIp.isEmpty()) {
        QHostAddress epAddr;
        if (epAddr.setAddress(ctx.endpointIp)) {
            const QString fam = (epAddr.protocol() == QAbstractSocket::IPv6Protocol) ? u"ip6"_s : u"ip"_s;
            s += u"        %1 daddr %2 return\n"_s.arg(fam, epAddr.toString());
        }
    }

    // Restore connection mark onto follow-up / TIME_WAIT packets while preserving upper bits
    s += u"        ct mark & 0x%1 == 0x%2 meta mark set meta mark & 0x%3 | 0x%2 return\n"_s
             .arg(maskHex, markHex, keepUpperHex);

    const QString tunnelDnsV4 = includeMode ? firstIpv4Address(ctx.dnsServers) : QString{};

    // In IncludeOnly mode, mark DNS (port 53) BEFORE skipping LAN so queries to router DNS (e.g. 192.168.1.1)
    // get redirected to tunnel DNS via dns_redirect and routed through the VPN.
    if (includeMode && !tunnelDnsV4.isEmpty()) {
        if (ctx.hasProcessSplitCgroup) {
            s += u"        socket cgroupv2 level 1 \"%1\" meta nfproto ipv4 meta l4proto { udp, tcp } th dport 53 meta mark set meta mark & 0x%2 | 0x%3 ct mark set ct mark & 0x%2 | 0x%3 return\n"_s
                     .arg(cgName, keepUpperHex, markHex);
        }
        for (const QString& cg : ctx.appCgroups) {
            const QString sanitized = sanitizeCgroupRelPath(cg);
            if (!sanitized.isEmpty()) {
                const int level = sanitized.count(u'/') + 1;
                s += u"        socket cgroupv2 level %1 \"%2\" meta nfproto ipv4 meta l4proto { udp, tcp } th dport 53 meta mark set meta mark & 0x%3 | 0x%4 ct mark set ct mark & 0x%3 | 0x%4 return\n"_s
                         .arg(level)
                         .arg(sanitized, keepUpperHex, markHex);
            }
        }
    }

    // Skip local/LAN destinations so local network services remain directly reachable
    if (ctx.bypassLan) {
        s += u"        ip daddr { 10.0.0.0/8, 127.0.0.0/8, 169.254.0.0/16, 172.16.0.0/12, 192.168.0.0/16, 224.0.0.0/4, 255.255.255.255 } return\n"_s;
        s += u"        ip6 daddr { ::1/128, fc00::/7, fe80::/10, ff00::/8 } return\n"_s;
    }

    if (ctx.hasProcessSplitCgroup) {
        s += u"        socket cgroupv2 level 1 \"%1\" meta mark set meta mark & 0x%2 | 0x%3 ct mark set ct mark & 0x%2 | 0x%3\n"_s
                 .arg(cgName, keepUpperHex, markHex);
    }
    for (const QString& cg : ctx.appCgroups) {
        const QString sanitized = sanitizeCgroupRelPath(cg);
        if (!sanitized.isEmpty()) {
            const int level = sanitized.count(u'/') + 1;
            s += u"        socket cgroupv2 level %1 \"%2\" meta mark set meta mark & 0x%3 | 0x%4 ct mark set ct mark & 0x%3 | 0x%4\n"_s
                     .arg(level)
                     .arg(sanitized, keepUpperHex, markHex);
        }
    }
    s += u"    }\n"_s;

    // In IncludeOnly mode, transparently redirect port 53 DNS of included apps to tunnel DNS
    if (includeMode && !tunnelDnsV4.isEmpty()) {
        s += u"    chain dns_redirect {\n"_s;
        s += u"        type nat hook output priority dstnat; policy accept;\n"_s;
        s += u"        meta mark & 0x%1 == 0x%2 meta nfproto ipv4 meta l4proto { udp, tcp } th dport 53 dnat ip to %3\n"_s
                 .arg(maskHex, markHex, tunnelDnsV4);
        s += u"    }\n"_s;
    }

    const QString safeIf = isSafeIfName(ctx.tunnelInterface) ? ctx.tunnelInterface : QString{};
    // Rewrite source IP when rerouted across interfaces:
    // - ExcludeListed: VPN IP -> physical egress NIC IP
    // - IncludeOnly:   physical NIC IP -> VPN TUN IP
    s += u"    chain nat_split {\n"_s;
    s += u"        type nat hook postrouting priority srcnat; policy accept;\n"_s;
    if (includeMode) {
        if (!safeIf.isEmpty()) {
            s += u"        meta mark & 0x%1 == 0x%2 oifname \"%3\" masquerade\n"_s
                     .arg(maskHex, markHex, safeIf);
        } else {
            s += u"        meta mark & 0x%1 == 0x%2 masquerade\n"_s.arg(maskHex, markHex);
        }
    } else {
        if (!safeIf.isEmpty()) {
            s += u"        meta mark & 0x%1 == 0x%2 oifname != \"%3\" masquerade\n"_s
                     .arg(maskHex, markHex, safeIf);
        } else {
            s += u"        meta mark & 0x%1 == 0x%2 masquerade\n"_s.arg(maskHex, markHex);
        }
    }
    s += u"    }\n"_s;

    // Clamp TCP SYN MSS to tunnel MTU so rerouted sockets (initial route MTU 1500 -> TUN MTU ~1376) never stall
    if (includeMode && !safeIf.isEmpty()) {
        s += u"    chain mss_clamp {\n"_s;
        s += u"        type filter hook postrouting priority mangle; policy accept;\n"_s;
        s += u"        oifname \"%1\" tcp flags syn / syn,rst tcp option maxseg size set rt mtu\n"_s
                 .arg(safeIf);
        s += u"    }\n"_s;
    }

    s += u"}\n"_s;
    return s;
}

QString FirewallManager::buildGuardRuleset(
    const ipc::KillSwitchPolicy& policy,
    const FirewallContext& ctx) {
    QString s;
    s.reserve(2048);

    const QString maskHex = QString::number(NetlinkRouteManager::kFwmarkMask, 16);
    const QString transportHex = QString::number(NetlinkRouteManager::kTunnelTransportMark, 16);
    const QString bypassHex = QString::number(NetlinkRouteManager::kAppBypassMark, 16);
    const QString tunnelAppHex = QString::number(NetlinkRouteManager::kAppTunnelMark, 16);
    const bool includeMode = (ctx.splitMode == ipc::SplitTunnelMode::IncludeOnly);

    s += u"table inet %1\n"_s.arg(QString::fromLatin1(kNftGuardTable));
    s += u"delete table inet %1\n"_s.arg(QString::fromLatin1(kNftGuardTable));
    s += u"table inet %1 {\n"_s.arg(QString::fromLatin1(kNftGuardTable));

    const QString safeIf = isSafeIfName(ctx.tunnelInterface) ? ctx.tunnelInterface : QString{};
    s += u"    chain output {\n"_s;
    if (includeMode && ctx.tunnelConnected) {
        // In IncludeOnly mode, unmarked traffic is intentionally direct; only enforce leak guard on VPN-marked apps
        s += u"        type filter hook output priority filter; policy accept;\n"_s;
        s += u"        oifname \"lo\" accept\n"_s;
        if (!safeIf.isEmpty()) {
            s += u"        meta mark & 0x%1 == 0x%2 oifname \"%3\" accept\n"_s
                     .arg(maskHex, tunnelAppHex, safeIf);
            if (policy.blockIpv6Leaks && !ctx.tunnelHasIpv6) {
                s += u"        meta mark & 0x%1 == 0x%2 meta nfproto ipv6 reject\n"_s
                         .arg(maskHex, tunnelAppHex);
            }
            s += u"        meta mark & 0x%1 == 0x%2 oifname != \"%3\" drop\n"_s
                     .arg(maskHex, tunnelAppHex, safeIf);
        }
        s += u"    }\n"_s;
        s += u"}\n"_s;
        return s;
    }

    s += u"        type filter hook output priority filter; policy drop;\n"_s;
    s += u"        oifname \"lo\" accept\n"_s;
    s += u"        ct state established,related accept\n"_s;

    // Allow DHCP
    s += u"        udp sport 68 udp dport 67 accept\n"_s;
    s += u"        udp sport 546 udp dport 547 accept\n"_s;

    if (policy.allowLan) {
        s += u"        ip daddr { 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16, 169.254.0.0/16, 224.0.0.0/4, 255.255.255.255 } accept\n"_s;
        s += u"        ip6 daddr { fc00::/7, fe80::/10, ff00::/8 } accept\n"_s;
    }

    if (ctx.tunnelConnected && !safeIf.isEmpty()) {
        // Allow amneziawg-go marked transport packets
        s += u"        meta mark & 0x%1 == 0x%2 accept\n"_s.arg(maskHex, transportHex);

        if (!ctx.endpointIp.isEmpty() && ctx.endpointPort > 0) {
            QHostAddress epAddr;
            if (epAddr.setAddress(ctx.endpointIp)) {
                const QString fam = (epAddr.protocol() == QAbstractSocket::IPv6Protocol) ? u"ip6"_s : u"ip"_s;
                s += u"        %1 daddr %2 udp dport %3 accept\n"_s
                         .arg(fam, epAddr.toString())
                         .arg(ctx.endpointPort);
            }
        }

        if (ctx.splitMode == ipc::SplitTunnelMode::ExcludeListed && hasActiveAppSplit(ctx)) {
            s += u"        meta mark & 0x%1 == 0x%2 accept\n"_s.arg(maskHex, bypassHex);
        }

        if (policy.blockDnsLeaks) {
            s += u"        oifname \"%1\" meta l4proto { tcp, udp } th dport 53 accept\n"_s.arg(safeIf);
            s += u"        meta l4proto { tcp, udp } th dport 53 reject\n"_s;
        }

        if (policy.blockIpv6Leaks && !ctx.tunnelHasIpv6) {
            s += u"        meta nfproto ipv6 oifname != \"lo\" reject\n"_s;
        }

        s += u"        oifname \"%1\" accept\n"_s.arg(safeIf);

        QStringList v4Excl;
        QStringList v6Excl;
        for (const QString& cidr : ctx.excludedCidrs) {
            if (auto p = net::parsePrefix(cidr)) {
                if (p->family == net::IpFamily::IPv4) {
                    v4Excl.append(p->toString());
                } else {
                    v6Excl.append(p->toString());
                }
            }
        }
        if (!v4Excl.isEmpty()) {
            s += u"        ip daddr { %1 } accept\n"_s.arg(v4Excl.join(u", "_s));
        }
        if (!v6Excl.isEmpty()) {
            s += u"        ip6 daddr { %1 } accept\n"_s.arg(v6Excl.join(u", "_s));
        }
    }

    s += u"    }\n"_s;
    s += u"}\n"_s;
    return s;
}

QString FirewallManager::buildNftRuleset(
    const ipc::KillSwitchPolicy& policy,
    const FirewallContext& ctx) {
    QString s;
    s.reserve(3072);

    if (hasActiveAppSplit(ctx)) {
        s += buildSplitRuleset(ctx);
        s += u"\n"_s;
    }

    s += buildGuardRuleset(policy, ctx);
    return s;
}

std::expected<void, QString> FirewallManager::runNft(const QString& script) {
    const QString nftBin = QStandardPaths::findExecutable(u"nft"_s);
    if (nftBin.isEmpty()) {
        return std::unexpected(u"nft binary not found in PATH"_s);
    }

    QProcess proc;
    proc.start(nftBin, {u"-f"_s, u"-"_s});
    if (!proc.waitForStarted(3000)) {
        return std::unexpected(u"Failed to start nft: %1"_s.arg(proc.errorString()));
    }
    proc.write(script.toUtf8());
    proc.closeWriteChannel();
    if (!proc.waitForFinished(5000)) {
        proc.kill();
        proc.waitForFinished(1000);
        return std::unexpected(u"nft command timed out"_s);
    }
    if (proc.exitCode() != 0) {
        const QString err = QString::fromUtf8(proc.readAllStandardError()).trimmed();
        return std::unexpected(u"nft exited with code %1: %2"_s.arg(proc.exitCode()).arg(err));
    }
    return {};
}

std::expected<void, QString> FirewallManager::applyAppSplit(const FirewallContext& ctx) {
    if (!hasActiveAppSplit(ctx)) {
        return teardownAppSplit();
    }
    if (!isNftAvailable()) {
        return std::unexpected(u"App split tunneling requires nftables ('nft' binary missing)"_s);
    }
    const QString script = buildSplitRuleset(ctx);
    if (auto res = runNft(script); !res) {
        return res;
    }
    m_splitArmed = true;
    log::info(u"Firewall"_s, u"Applied nftables app split table inet %1 (mode=%2)"_s
                                 .arg(QString::fromLatin1(kNftSplitTable))
                                 .arg(ctx.splitMode == ipc::SplitTunnelMode::IncludeOnly
                                          ? u"include-only"_s
                                          : u"exclude-listed"_s));
    return {};
}

std::expected<void, QString> FirewallManager::teardownAppSplit() {
    if (isNftAvailable()) {
        const QString script = u"table inet %1\ndelete table inet %1\ntable inet %2\ndelete table inet %2\n"_s
                                   .arg(QString::fromLatin1(kNftSplitTable),
                                        QString::fromLatin1(kLegacyNftBypassTable));
        (void)runNft(script);
    }
    m_splitArmed = false;
    return {};
}

std::expected<void, QString> FirewallManager::apply(
    const ipc::KillSwitchPolicy& policy,
    const FirewallContext& ctx) {
    if (!policy.enabled && !(policy.strictMode && !ctx.tunnelConnected)) {
        return teardown();
    }

    if (!isNftAvailable()) {
        return std::unexpected(u"Kill Switch requires nftables ('nft' executable not installed)"_s);
    }

    const QString ruleset = buildGuardRuleset(policy, ctx);
    if (auto res = runNft(ruleset); !res) {
        return res;
    }

    m_armed = true;
    log::info(u"Firewall"_s, u"Applied nftables kill switch table inet %1 (connected=%2, strict=%3)"_s
                                 .arg(QString::fromLatin1(kNftGuardTable))
                                 .arg(ctx.tunnelConnected ? u"yes"_s : u"no"_s)
                                 .arg(policy.strictMode ? u"yes"_s : u"no"_s));
    return {};
}

std::expected<void, QString> FirewallManager::teardown() {
    const bool wasArmed = m_armed;
    if (isNftAvailable()) {
        const QString script = u"table inet %1\ndelete table inet %1\n"_s.arg(
            QString::fromLatin1(kNftGuardTable));
        (void)runNft(script);
    }
    m_armed = false;
    if (wasArmed) {
        log::info(u"Firewall"_s, u"Removed nftables kill switch table inet %1"_s.arg(
            QString::fromLatin1(kNftGuardTable)));
    }
    return {};
}

} // namespace lethe::daemon
