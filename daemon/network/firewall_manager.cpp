#include "daemon/network/firewall_manager.h"

#include "common/ipc/ipc_protocol.h"
#include "common/logging/logger.h"
#include "common/network/cidr.h"
#include "daemon/network/netlink_route_manager.h"
#include "daemon/network/process_bypass_manager.h"

#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QProcess>
#include <QStandardPaths>

#include <sys/stat.h>
#include <unistd.h>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

namespace {

constexpr auto kNftGuardTable = "lethe_guard";
constexpr auto kNftSplitTable = "lethe_split";
constexpr auto kLegacyNftBypassTable = "lethe_bypass";

bool isTrustedRootExecutable(const QString& path) {
    const QByteArray raw = QFile::encodeName(path);
    struct stat st {};
    if (::stat(raw.constData(), &st) != 0) {
        return false;
    }
    if (!S_ISREG(st.st_mode) || (st.st_mode & S_IXUSR) == 0) {
        return false;
    }
    if (::geteuid() == 0) {
        constexpr mode_t kGroupOtherWrite = static_cast<mode_t>(S_IWGRP) | static_cast<mode_t>(S_IWOTH);
        if (st.st_uid != 0 || (st.st_mode & kGroupOtherWrite) != 0) {
            return false;
        }
        const QByteArray parentRaw = QFile::encodeName(QFileInfo(path).absolutePath());
        struct stat pst {};
        if (::stat(parentRaw.constData(), &pst) != 0 || pst.st_uid != 0
            || (pst.st_mode & kGroupOtherWrite) != 0) {
            return false;
        }
    }
    return true;
}

QString firstAddressByFamily(const QStringList& list, QAbstractSocket::NetworkLayerProtocol proto) {
    for (const QString& entry : list) {
        QHostAddress addr;
        const QString cleaned = entry.section(u'/', 0, 0).trimmed();
        if (addr.setAddress(cleaned) && addr.protocol() == proto) {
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

void splitAndMergeCidrs(
    const QStringList& rawCidrs,
    QStringList& outV4,
    QStringList& outV6) {
    QList<net::IpPrefix> v4List;
    QList<net::IpPrefix> v6List;
    for (const QString& cidr : rawCidrs) {
        if (auto p = net::parsePrefix(cidr)) {
            if (p->isDefaultRoute()) {
                continue;
            }
            if (p->family == net::IpFamily::IPv4) {
                v4List.append(*p);
            } else {
                v6List.append(*p);
            }
        }
    }
    for (const auto& p : net::mergePrefixes(v4List)) {
        outV4.append(p.toString());
    }
    for (const auto& p : net::mergePrefixes(v6List)) {
        outV6.append(p.toString());
    }
}

QStringList collectValidCgroups(const QStringList& rawCgroups, bool filterExisting) {
    QStringList out;
    for (const QString& cg : rawCgroups) {
        const QString sanitized = ipc::sanitizeCgroupRelPath(cg);
        if (sanitized.isEmpty()) {
            continue;
        }
        if (filterExisting && !QDir(u"/sys/fs/cgroup/"_s + sanitized).exists()) {
            log::warning(u"Firewall"_s,
                         u"Skipping non-existent cgroup v2 path in nftables ruleset: %1"_s.arg(sanitized));
            continue;
        }
        if (!out.contains(sanitized)) {
            out.append(sanitized);
        }
    }
    return out;
}

} // namespace

FirewallManager::~FirewallManager() {
    if (m_splitArmed) {
        (void)teardownAppSplit(true);
    }
    if (m_armed && !m_preserveStrictOnDestroy) {
        (void)teardown(true);
    }
}

QString FirewallManager::findTrustedNftBinary() {
    static QString cached;
    if (!cached.isEmpty() && isTrustedRootExecutable(cached)) {
        return cached;
    }
    static const QStringList kFixedPaths = {
        u"/usr/sbin/nft"_s,
        u"/sbin/nft"_s,
        u"/usr/bin/nft"_s,
        u"/bin/nft"_s,
    };
    for (const QString& candidate : kFixedPaths) {
        if (isTrustedRootExecutable(candidate)) {
            cached = candidate;
            return cached;
        }
    }
    if (::geteuid() != 0) {
        const QString inPath = QStandardPaths::findExecutable(u"nft"_s);
        if (!inPath.isEmpty()) {
            cached = inPath;
            return cached;
        }
    }
    return {};
}

bool FirewallManager::isNftAvailable() {
    return !findTrustedNftBinary().isEmpty();
}

bool FirewallManager::isIptablesAvailable() {
    static const QStringList kFixedPaths = {
        u"/usr/sbin/iptables"_s,
        u"/sbin/iptables"_s,
        u"/usr/bin/iptables"_s,
    };
    for (const QString& p : kFixedPaths) {
        if (QFileInfo::exists(p) && QFileInfo(p).isExecutable()) {
            return true;
        }
    }
    return (::geteuid() != 0) && !QStandardPaths::findExecutable(u"iptables"_s).isEmpty();
}

QString FirewallManager::buildSplitRuleset(const FirewallContext& ctx, bool filterExistingCgroups) {
    QString s;
    s.reserve(2560);

    const bool includeMode = (ctx.splitMode == ipc::SplitTunnelMode::IncludeOnly);
    const uint32_t markVal = includeMode
        ? NetlinkRouteManager::kAppTunnelMark
        : NetlinkRouteManager::kAppBypassMark;
    const QString markHex = QString::number(markVal, 16);
    const QString maskHex = QString::number(NetlinkRouteManager::kFwmarkMask, 16);
    const QString keepUpperHex = QString::number(~NetlinkRouteManager::kFwmarkMask, 16);
    const QString cgName = QString::fromLatin1(ProcessBypassManager::kCgroupName);

    const bool emitProcessCg = ctx.hasProcessSplitCgroup
        && (!filterExistingCgroups || QDir(QString::fromLatin1(ProcessBypassManager::kCgroupDir)).exists());
    const QStringList validCgroups = collectValidCgroups(ctx.appCgroups, filterExistingCgroups);

    // Clean up legacy table name if present
    s += u"table inet %1\n"_s.arg(QString::fromLatin1(kLegacyNftBypassTable));
    s += u"delete table inet %1\n"_s.arg(QString::fromLatin1(kLegacyNftBypassTable));

    s += u"table inet %1\n"_s.arg(QString::fromLatin1(kNftSplitTable));
    s += u"delete table inet %1\n"_s.arg(QString::fromLatin1(kNftSplitTable));
    s += u"table inet %1 {\n"_s.arg(QString::fromLatin1(kNftSplitTable));

    s += u"    chain route_split {\n"_s;
    s += u"        type route hook output priority mangle; policy accept;\n"_s;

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

    const QString tunnelDnsV4 = includeMode
        ? firstAddressByFamily(ctx.dnsServers, QAbstractSocket::IPv4Protocol)
        : QString{};
    const QString tunnelDnsV6 = (includeMode && ctx.tunnelHasIpv6)
        ? firstAddressByFamily(ctx.dnsServers, QAbstractSocket::IPv6Protocol)
        : QString{};

    // In IncludeOnly mode, mark DNS (port 53) BEFORE skipping loopback ("lo") and LAN so queries to
    // systemd-resolved (127.0.0.53) or router DNS (192.168.1.1) are intercepted and DNAT'd into the VPN!
    if (includeMode && (!tunnelDnsV4.isEmpty() || !tunnelDnsV6.isEmpty())) {
        if (emitProcessCg) {
            s += u"        ct state new socket cgroupv2 level 1 \"%1\" meta l4proto { udp, tcp } th dport 53 meta mark set meta mark & 0x%2 | 0x%3 ct mark set ct mark & 0x%2 | 0x%3 return\n"_s
                     .arg(cgName, keepUpperHex, markHex);
        }
        for (const QString& sanitized : validCgroups) {
            const int level = static_cast<int>(sanitized.count(u'/')) + 1;
            s += u"        ct state new socket cgroupv2 level %1 \"%2\" meta l4proto { udp, tcp } th dport 53 meta mark set meta mark & 0x%3 | 0x%4 ct mark set ct mark & 0x%3 | 0x%4 return\n"_s
                     .arg(level)
                     .arg(sanitized, keepUpperHex, markHex);
        }
    }

    s += u"        oifname \"lo\" return\n"_s;

    // Skip local/LAN destinations so local network services remain directly reachable
    if (ctx.bypassLan) {
        s += u"        ip daddr { 10.0.0.0/8, 127.0.0.0/8, 169.254.0.0/16, 172.16.0.0/12, 192.168.0.0/16, 224.0.0.0/4, 255.255.255.255 } return\n"_s;
        s += u"        ip6 daddr { ::1/128, fc00::/7, fe80::/10, ff00::/8 } return\n"_s;
    }

    // Restrict initial cgroup marking to ct state new so pre-existing sockets aren't broken mid-stream without NAT
    if (emitProcessCg) {
        s += u"        ct state new socket cgroupv2 level 1 \"%1\" meta mark set meta mark & 0x%2 | 0x%3 ct mark set ct mark & 0x%2 | 0x%3\n"_s
                 .arg(cgName, keepUpperHex, markHex);
    }
    for (const QString& sanitized : validCgroups) {
        const int level = static_cast<int>(sanitized.count(u'/')) + 1;
        s += u"        ct state new socket cgroupv2 level %1 \"%2\" meta mark set meta mark & 0x%3 | 0x%4 ct mark set ct mark & 0x%3 | 0x%4\n"_s
                 .arg(level)
                 .arg(sanitized, keepUpperHex, markHex);
    }
    s += u"    }\n"_s;

    // In IncludeOnly mode, transparently redirect port 53 DNS of included apps to tunnel DNS
    if (includeMode && (!tunnelDnsV4.isEmpty() || !tunnelDnsV6.isEmpty())) {
        s += u"    chain dns_redirect {\n"_s;
        s += u"        type nat hook output priority dstnat; policy accept;\n"_s;
        if (!tunnelDnsV4.isEmpty()) {
            s += u"        meta mark & 0x%1 == 0x%2 meta nfproto ipv4 meta l4proto { udp, tcp } th dport 53 dnat ip to %3\n"_s
                     .arg(maskHex, markHex, tunnelDnsV4);
        }
        if (!tunnelDnsV6.isEmpty()) {
            s += u"        meta mark & 0x%1 == 0x%2 meta nfproto ipv6 meta l4proto { udp, tcp } th dport 53 dnat ip6 to %3\n"_s
                     .arg(maskHex, markHex, tunnelDnsV6);
        }
        s += u"    }\n"_s;
    }

    const QString safeIf = ipc::isValidTunnelInterfaceName(ctx.tunnelInterface) ? ctx.tunnelInterface : QString{};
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

    // Clamp TCP SYN MSS to tunnel MTU using portable nftables syntax
    if (includeMode && !safeIf.isEmpty()) {
        s += u"    chain mss_clamp {\n"_s;
        s += u"        type filter hook postrouting priority mangle; policy accept;\n"_s;
        s += u"        oifname \"%1\" tcp flags & (syn | rst) == syn tcp option maxseg size set rt mtu\n"_s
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
    s.reserve(2560);

    const QString maskHex = QString::number(NetlinkRouteManager::kFwmarkMask, 16);
    const QString transportHex = QString::number(NetlinkRouteManager::kTunnelTransportMark, 16);
    const QString bypassHex = QString::number(NetlinkRouteManager::kAppBypassMark, 16);
    const QString tunnelAppHex = QString::number(NetlinkRouteManager::kAppTunnelMark, 16);
    const bool includeMode = (ctx.splitMode == ipc::SplitTunnelMode::IncludeOnly);

    QStringList v4Excl;
    QStringList v6Excl;
    splitAndMergeCidrs(ctx.excludedCidrs, v4Excl, v6Excl);

    QStringList v4Incl;
    QStringList v6Incl;
    splitAndMergeCidrs(ctx.includedCidrs, v4Incl, v6Incl);

    s += u"table inet %1\n"_s.arg(QString::fromLatin1(kNftGuardTable));
    s += u"delete table inet %1\n"_s.arg(QString::fromLatin1(kNftGuardTable));
    s += u"table inet %1 {\n"_s.arg(QString::fromLatin1(kNftGuardTable));

    const QString safeIf = ipc::isValidTunnelInterfaceName(ctx.tunnelInterface) ? ctx.tunnelInterface : QString{};

    if (includeMode && ctx.tunnelConnected) {
        if (!v4Incl.isEmpty()) {
            s += u"    set included_v4 {\n        type ipv4_addr;\n        flags interval;\n        auto-merge;\n        elements = { %1 }\n    }\n"_s
                     .arg(v4Incl.join(u", "_s));
        }
        if (!v6Incl.isEmpty()) {
            s += u"    set included_v6 {\n        type ipv6_addr;\n        flags interval;\n        auto-merge;\n        elements = { %1 }\n    }\n"_s
                     .arg(v6Incl.join(u", "_s));
        }

        // In IncludeOnly mode, unmarked traffic is intentionally direct; enforce leak guard on VPN-marked apps & included CIDRs
        s += u"    chain output {\n"_s;
        s += u"        type filter hook output priority filter; policy accept;\n"_s;
        if (!safeIf.isEmpty()) {
            s += u"        meta mark & 0x%1 == 0x%2 oifname \"%3\" accept\n"_s
                     .arg(maskHex, tunnelAppHex, safeIf);
            if (!ctx.tunnelHasIpv6) {
                // Reject IPv6 DNS & IPv6 leaks from VPN-marked apps when tunnel is IPv4-only
                s += u"        meta mark & 0x%1 == 0x%2 meta nfproto ipv6 meta l4proto { tcp, udp } th dport 53 reject\n"_s
                         .arg(maskHex, tunnelAppHex);
                if (policy.blockIpv6Leaks) {
                    s += u"        meta mark & 0x%1 == 0x%2 meta nfproto ipv6 reject\n"_s
                             .arg(maskHex, tunnelAppHex);
                }
            }
            s += u"        meta mark & 0x%1 == 0x%2 oifname != \"%3\" drop\n"_s
                     .arg(maskHex, tunnelAppHex, safeIf);
            if (!v4Incl.isEmpty()) {
                s += u"        ip daddr @included_v4 oifname != \"%1\" drop\n"_s.arg(safeIf);
            }
            if (!v6Incl.isEmpty()) {
                s += u"        ip6 daddr @included_v6 oifname != \"%1\" drop\n"_s.arg(safeIf);
            }
        }
        s += u"        oifname \"lo\" accept\n"_s;
        s += u"    }\n"_s;
        s += u"}\n"_s;
        return s;
    }

    if (ctx.tunnelConnected) {
        if (!v4Excl.isEmpty()) {
            s += u"    set excluded_v4 {\n        type ipv4_addr;\n        flags interval;\n        auto-merge;\n        elements = { %1 }\n    }\n"_s
                     .arg(v4Excl.join(u", "_s));
        }
        if (!v6Excl.isEmpty()) {
            s += u"    set excluded_v6 {\n        type ipv6_addr;\n        flags interval;\n        auto-merge;\n        elements = { %1 }\n    }\n"_s
                     .arg(v6Excl.join(u", "_s));
        }
    }

    s += u"    chain output {\n"_s;
    s += u"        type filter hook output priority filter; policy drop;\n"_s;
    s += u"        oifname \"lo\" accept\n"_s;

    // Allow DHCP lease renewal
    s += u"        udp sport 68 udp dport 67 accept\n"_s;
    s += u"        udp sport 546 udp dport 547 accept\n"_s;

    if (ctx.tunnelConnected && !safeIf.isEmpty()) {
        // Allow amneziawg-go marked encrypted UDP transport strictly to endpoint when known
        QHostAddress epAddr;
        const bool hasExactEp = !ctx.endpointIp.isEmpty() && ctx.endpointPort > 0
            && epAddr.setAddress(ctx.endpointIp);
        if (hasExactEp) {
            const QString fam = (epAddr.protocol() == QAbstractSocket::IPv6Protocol) ? u"ip6"_s : u"ip"_s;
            s += u"        meta mark & 0x%1 == 0x%2 %3 daddr %4 udp dport %5 accept\n"_s
                     .arg(maskHex, transportHex, fam, epAddr.toString())
                     .arg(ctx.endpointPort);
        } else {
            s += u"        meta mark & 0x%1 == 0x%2 accept\n"_s.arg(maskHex, transportHex);
        }

        if (ctx.splitMode == ipc::SplitTunnelMode::ExcludeListed && hasActiveAppSplit(ctx)) {
            s += u"        meta mark & 0x%1 == 0x%2 accept\n"_s.arg(maskHex, bypassHex);
        }

        // Enforce DNS leak protection BEFORE allowLan so router DNS (e.g. 192.168.1.1:53) cannot leak
        if (policy.blockDnsLeaks) {
            s += u"        oifname \"%1\" meta l4proto { tcp, udp } th dport { 53, 853 } accept\n"_s.arg(safeIf);
            s += u"        meta l4proto { tcp, udp } th dport { 53, 853 } reject\n"_s;
        }

        if (policy.allowLan) {
            s += u"        ip daddr { 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16, 169.254.0.0/16, 224.0.0.0/4, 255.255.255.255 } accept\n"_s;
            s += u"        ip6 daddr { fc00::/7, fe80::/10, ff00::/8 } accept\n"_s;
        }

        // Permit explicit excluded CIDRs (IPv4 & IPv6) BEFORE blockIpv6Leaks
        if (!v4Excl.isEmpty()) {
            s += u"        ip daddr @excluded_v4 accept\n"_s;
        }
        if (!v6Excl.isEmpty()) {
            s += u"        ip6 daddr @excluded_v6 accept\n"_s;
        }

        if (policy.blockIpv6Leaks && !ctx.tunnelHasIpv6) {
            s += u"        meta nfproto ipv6 oifname != \"lo\" reject\n"_s;
        }

        s += u"        oifname \"%1\" accept\n"_s.arg(safeIf);
    } else {
        // Strict disconnected lockdown: block DNS before allowLan, permit only loopback, DHCP, and optional LAN
        if (policy.blockDnsLeaks) {
            s += u"        meta l4proto { tcp, udp } th dport { 53, 853 } reject\n"_s;
        }
        if (policy.allowLan) {
            s += u"        ip daddr { 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16, 169.254.0.0/16, 224.0.0.0/4, 255.255.255.255 } accept\n"_s;
            s += u"        ip6 daddr { fc00::/7, fe80::/10, ff00::/8 } accept\n"_s;
        }
    }

    s += u"    }\n"_s;

    // Prevent forwarded traffic leaks (e.g., Docker containers / VMs when ip_forward=1)
    s += u"    chain forward {\n"_s;
    s += u"        type filter hook forward priority filter; policy drop;\n"_s;
    if (ctx.tunnelConnected && !safeIf.isEmpty()) {
        s += u"        oifname \"%1\" accept\n"_s.arg(safeIf);
        s += u"        iifname \"%1\" ct state established,related accept\n"_s.arg(safeIf);
    }
    if (policy.allowLan) {
        s += u"        ip daddr { 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16 } accept\n"_s;
        s += u"        ip6 daddr { fc00::/7, fe80::/10 } accept\n"_s;
    }
    s += u"    }\n"_s;

    s += u"}\n"_s;
    return s;
}

QString FirewallManager::buildNftRuleset(
    const ipc::KillSwitchPolicy& policy,
    const FirewallContext& ctx) {
    QString s;
    s.reserve(3584);

    if (hasActiveAppSplit(ctx)) {
        s += buildSplitRuleset(ctx, false);
        s += u"\n"_s;
    }

    s += buildGuardRuleset(policy, ctx);
    return s;
}

std::expected<void, QString> FirewallManager::runNft(const QString& script) {
    const QString nftBin = findTrustedNftBinary();
    if (nftBin.isEmpty()) {
        return std::unexpected(u"Trusted nft binary not found"_s);
    }

    QProcess proc;
    proc.start(nftBin, {u"-f"_s, u"-"_s});
    if (!proc.waitForStarted(3000)) {
        return std::unexpected(u"Failed to start nft: %1"_s.arg(proc.errorString()));
    }
    const QByteArray utf8 = script.toUtf8();
    if (proc.write(utf8) != utf8.size()) {
        proc.kill();
        proc.waitForFinished(1000);
        return std::unexpected(u"Failed writing ruleset to nft stdin"_s);
    }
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

std::expected<void, QString> FirewallManager::applyCombined(
    const ipc::KillSwitchPolicy& policy,
    const FirewallContext& ctx) {
    const bool wantSplit = hasActiveAppSplit(ctx);
    const bool wantGuard = policy.enabled && (ctx.tunnelConnected || policy.strictMode);

    if (!wantSplit && !wantGuard && !m_splitArmed && !m_armed) {
        return {};
    }
    if (!isNftAvailable()) {
        if (wantSplit || wantGuard) {
            return std::unexpected(u"Firewall rules require nftables ('nft' binary missing)"_s);
        }
        return {};
    }

    QString script;
    script.reserve(4096);

    if (wantSplit) {
        script += buildSplitRuleset(ctx, true);
        script += u'\n';
    } else if (m_splitArmed) {
        script += u"table inet %1\ndelete table inet %1\ntable inet %2\ndelete table inet %2\n"_s
                      .arg(QString::fromLatin1(kNftSplitTable), QString::fromLatin1(kLegacyNftBypassTable));
    }

    if (wantGuard) {
        script += buildGuardRuleset(policy, ctx);
    } else if (m_armed) {
        script += u"table inet %1\ndelete table inet %1\n"_s.arg(QString::fromLatin1(kNftGuardTable));
    }

    if (script.isEmpty()) {
        return {};
    }

    if (auto res = runNft(script); !res) {
        return res;
    }

    m_splitArmed = wantSplit;
    m_armed = wantGuard;
    m_preserveStrictOnDestroy = policy.enabled && policy.strictMode;

    if (wantSplit) {
        log::info(u"Firewall"_s, u"Applied nftables app split table inet %1 (mode=%2)"_s
                                     .arg(QString::fromLatin1(kNftSplitTable))
                                     .arg(ctx.splitMode == ipc::SplitTunnelMode::IncludeOnly
                                              ? u"include-only"_s
                                              : u"exclude-listed"_s));
    }
    if (wantGuard) {
        log::info(u"Firewall"_s, u"Applied nftables kill switch table inet %1 (connected=%2, strict=%3)"_s
                                     .arg(QString::fromLatin1(kNftGuardTable))
                                     .arg(ctx.tunnelConnected ? u"yes"_s : u"no"_s)
                                     .arg(policy.strictMode ? u"yes"_s : u"no"_s));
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
    const QString script = buildSplitRuleset(ctx, true);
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

std::expected<void, QString> FirewallManager::teardownAppSplit(bool force) {
    if (!m_splitArmed && !force) {
        return {};
    }
    if (isNftAvailable()) {
        const QString script = u"table inet %1\ndelete table inet %1\ntable inet %2\ndelete table inet %2\n"_s
                                   .arg(QString::fromLatin1(kNftSplitTable),
                                        QString::fromLatin1(kLegacyNftBypassTable));
        if (auto res = runNft(script); !res) {
            return res;
        }
    }
    m_splitArmed = false;
    return {};
}

std::expected<void, QString> FirewallManager::apply(
    const ipc::KillSwitchPolicy& policy,
    const FirewallContext& ctx) {
    if (!policy.enabled || (!ctx.tunnelConnected && !policy.strictMode)) {
        m_preserveStrictOnDestroy = false;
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
    m_preserveStrictOnDestroy = policy.enabled && policy.strictMode;
    log::info(u"Firewall"_s, u"Applied nftables kill switch table inet %1 (connected=%2, strict=%3)"_s
                                 .arg(QString::fromLatin1(kNftGuardTable))
                                 .arg(ctx.tunnelConnected ? u"yes"_s : u"no"_s)
                                 .arg(policy.strictMode ? u"yes"_s : u"no"_s));
    return {};
}

std::expected<void, QString> FirewallManager::teardown(bool force) {
    if (!m_armed && !force) {
        m_preserveStrictOnDestroy = false;
        return {};
    }
    const bool wasArmed = m_armed;
    if (isNftAvailable()) {
        const QString script = u"table inet %1\ndelete table inet %1\n"_s.arg(
            QString::fromLatin1(kNftGuardTable));
        if (auto res = runNft(script); !res) {
            return res;
        }
    }
    m_armed = false;
    m_preserveStrictOnDestroy = false;
    if (wasArmed) {
        log::info(u"Firewall"_s, u"Removed nftables kill switch table inet %1"_s.arg(
            QString::fromLatin1(kNftGuardTable)));
    }
    return {};
}

std::expected<void, QString> FirewallManager::cleanupStaleTables(bool keepGuard) {
    if (!isNftAvailable()) {
        return {};
    }
    QString script = u"table inet %1\ndelete table inet %1\ntable inet %2\ndelete table inet %2\n"_s
                         .arg(QString::fromLatin1(kNftSplitTable), QString::fromLatin1(kLegacyNftBypassTable));
    if (!keepGuard) {
        script += u"table inet %1\ndelete table inet %1\n"_s.arg(QString::fromLatin1(kNftGuardTable));
    }
    return runNft(script);
}

} // namespace lethe::daemon
