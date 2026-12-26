#include "common/ipc/ipc_protocol.h"
#include "common/network/cidr.h"
#include "common/system/process_scanner.h"
#include "daemon/network/firewall_manager.h"
#include "daemon/network/netlink_route_manager.h"

#include <QCoreApplication>

#include <gtest/gtest.h>

using namespace Qt::StringLiterals;
using namespace lethe::net;

TEST(NetworkCidr, ParseAndMaskIPv4AndIPv6) {
    auto p4 = parsePrefix(u"192.168.1.42/24"_s);
    ASSERT_TRUE(p4.has_value());
    EXPECT_EQ(p4->toString(), u"192.168.1.0/24"_s);
    EXPECT_TRUE(p4->contains(QHostAddress(u"192.168.1.254"_s)));
    EXPECT_FALSE(p4->contains(QHostAddress(u"192.168.2.1"_s)));
    EXPECT_TRUE(p4->isPrivateOrLinkLocal());

    auto bare = parsePrefix(u"8.8.8.8"_s);
    ASSERT_TRUE(bare.has_value());
    EXPECT_EQ(bare->toString(), u"8.8.8.8/32"_s);
    EXPECT_FALSE(bare->isPrivateOrLinkLocal());

    auto p6 = parsePrefix(u"2001:db8:abcd::1234/48"_s);
    ASSERT_TRUE(p6.has_value());
    EXPECT_EQ(p6->toString(), u"2001:db8:abcd::/48"_s);
    EXPECT_TRUE(p6->contains(QHostAddress(u"2001:db8:abcd:ffff::1"_s)));
    EXPECT_FALSE(p6->contains(QHostAddress(u"2001:db8:abce::1"_s)));
}

TEST(NetworkCidr, DefaultRouteHalfSplit) {
    auto def4 = parsePrefix(u"0.0.0.0/0"_s);
    ASSERT_TRUE(def4.has_value());
    EXPECT_TRUE(def4->isDefaultRoute());
    const auto [lo4, hi4] = def4->splitHalves();
    EXPECT_EQ(lo4.toString(), u"0.0.0.0/1"_s);
    EXPECT_EQ(hi4.toString(), u"128.0.0.0/1"_s);

    auto def6 = parsePrefix(u"::/0"_s);
    ASSERT_TRUE(def6.has_value());
    const auto [lo6, hi6] = def6->splitHalves();
    EXPECT_EQ(lo6.toString(), u"::/1"_s);
    EXPECT_EQ(hi6.toString(), u"8000::/1"_s);
}

TEST(NetworkCidr, SubtractExcludedRemovesPrefixCleanly) {
    const auto base = *parsePrefix(u"10.0.0.0/22"_s);
    const auto excl = *parsePrefix(u"10.0.1.0/24"_s);
    const auto remaining = subtractExcluded({base}, {excl});

    EXPECT_FALSE(remaining.isEmpty());
    for (const auto& p : remaining) {
        EXPECT_FALSE(p.contains(QHostAddress(u"10.0.1.55"_s)));
    }
    bool coversZero = false;
    bool coversTwo = false;
    for (const auto& p : remaining) {
        if (p.contains(QHostAddress(u"10.0.0.5"_s))) coversZero = true;
        if (p.contains(QHostAddress(u"10.0.2.5"_s))) coversTwo = true;
    }
    EXPECT_TRUE(coversZero);
    EXPECT_TRUE(coversTwo);
}

TEST(NetworkCidr, MergePrefixesCoalescesAdjacentAndOverlapping) {
    const auto p1 = *parsePrefix(u"10.0.0.0/25"_s);
    const auto p2 = *parsePrefix(u"10.0.0.128/25"_s);
    const auto p3 = *parsePrefix(u"10.0.0.64/26"_s); // subset of p1
    const auto merged4 = mergePrefixes({p2, p3, p1});
    ASSERT_EQ(merged4.size(), 1);
    EXPECT_EQ(merged4.first().toString(), u"10.0.0.0/24"_s);

    const auto v6a = *parsePrefix(u"2001:db8::/33"_s);
    const auto v6b = *parsePrefix(u"2001:db8:8000::/33"_s);
    const auto merged6 = mergePrefixes({v6b, v6a});
    ASSERT_EQ(merged6.size(), 1);
    EXPECT_EQ(merged6.first().toString(), u"2001:db8::/32"_s);
}

TEST(NetworkCidr, ParseEndpointIpv4HostnameIpv6) {
    auto e1 = parseEndpoint(u"vpn.example.org:55424"_s);
    ASSERT_TRUE(e1.has_value());
    EXPECT_EQ(e1->host, u"vpn.example.org"_s);
    EXPECT_EQ(e1->port, 55424);

    auto e2 = parseEndpoint(u"[2001:db8::1]:51820"_s);
    ASSERT_TRUE(e2.has_value());
    EXPECT_EQ(e2->host, u"2001:db8::1"_s);
    EXPECT_EQ(e2->port, 51820);
    EXPECT_EQ(e2->toString(), u"[2001:db8::1]:51820"_s);

    EXPECT_FALSE(parseEndpoint(u"example.org:0"_s).has_value());
    EXPECT_FALSE(parseEndpoint(u"example.org:70000"_s).has_value());
    EXPECT_FALSE(parseEndpoint(u"just-a-host"_s).has_value());
    // Reject control chars, leading hyphen (option injection), whitespace, and shell metachars
    EXPECT_FALSE(parseEndpoint(u"-evil.example:51820"_s).has_value());
    EXPECT_FALSE(parseEndpoint(u"vpn.example\n:51820"_s).has_value());
    EXPECT_FALSE(parseEndpoint(u"vpn.example\r:51820"_s).has_value());
    EXPECT_FALSE(parseEndpoint(u"vpn example:51820"_s).has_value());
    EXPECT_FALSE(parseEndpoint(u"vpn;id:51820"_s).has_value());
}

TEST(IpcValidation, InterfaceNameAndCgroupPathSanitization) {
    EXPECT_TRUE(lethe::ipc::isValidTunnelInterfaceName(u"lethe0"_s));
    EXPECT_TRUE(lethe::ipc::isValidTunnelInterfaceName(u"wg-0_test1"_s));
    EXPECT_FALSE(lethe::ipc::isValidTunnelInterfaceName(u""_s));
    EXPECT_FALSE(lethe::ipc::isValidTunnelInterfaceName(u"sixteenchars1234"_s));
    EXPECT_FALSE(lethe::ipc::isValidTunnelInterfaceName(u"../eth0"_s));
    EXPECT_FALSE(lethe::ipc::isValidTunnelInterfaceName(u"bad name"_s));
    EXPECT_FALSE(lethe::ipc::isValidTunnelInterfaceName(u"bad;name"_s));

    EXPECT_EQ(lethe::ipc::sanitizeCgroupRelPath(u"/user.slice//user-1000.slice/app-firefox.slice/"_s),
              u"user.slice/user-1000.slice/app-firefox.slice"_s);
    EXPECT_TRUE(lethe::ipc::sanitizeCgroupRelPath(u"user.slice/../root.slice"_s).isEmpty());
    EXPECT_TRUE(lethe::ipc::sanitizeCgroupRelPath(u"user.slice/bad\"quote"_s).isEmpty());
    EXPECT_TRUE(lethe::ipc::sanitizeCgroupRelPath(u"user.slice/bad\nline"_s).isEmpty());
    EXPECT_TRUE(lethe::ipc::sanitizeCgroupRelPath(u"   "_s).isEmpty());
}

TEST(Firewall, GeneratesAtomicNftablesRulesetExcludeAndIncludeModes) {
    lethe::ipc::KillSwitchPolicy pol;
    pol.enabled = true;
    pol.allowLan = true;
    pol.blockIpv6Leaks = true;
    pol.blockDnsLeaks = true;

    // 1. ExcludeListed mode: apps in lethe_split get 0x4c54 (preserving upper bits) and bypass masquerade
    lethe::daemon::FirewallContext exclCtx;
    exclCtx.tunnelInterface = u"lethe0"_s;
    exclCtx.endpointIp = u"198.51.100.42"_s;
    exclCtx.endpointPort = 55424;
    exclCtx.dnsServers = {u"1.1.1.1"_s};
    exclCtx.excludedCidrs = {u"192.0.2.0/24"_s, u"2001:db8::/32"_s};
    exclCtx.appCgroups = {u"user.slice/user-1000.slice/app-firefox.slice"_s};
    exclCtx.splitMode = lethe::ipc::SplitTunnelMode::ExcludeListed;
    exclCtx.hasProcessSplitCgroup = true;
    exclCtx.tunnelConnected = true;

    const QString exclRules = lethe::daemon::FirewallManager::buildNftRuleset(pol, exclCtx);
    EXPECT_TRUE(exclRules.contains(u"table inet lethe_guard"_s));
    EXPECT_TRUE(exclRules.contains(u"table inet lethe_split"_s));
    EXPECT_TRUE(exclRules.contains(u"policy drop;"_s));
    // Hardened transport rule binds fwmark AND exact endpoint/port together
    EXPECT_TRUE(exclRules.contains(u"meta mark & 0xffff == 0xca6c ip daddr 198.51.100.42 udp dport 55424 accept"_s));
    EXPECT_TRUE(exclRules.contains(u"meta mark & 0xffff == 0x4c54 accept"_s));
    EXPECT_TRUE(exclRules.contains(u"oifname \"lethe0\" accept"_s));
    EXPECT_TRUE(exclRules.contains(u"meta nfproto ipv6 oifname != \"lo\" reject"_s));
    EXPECT_TRUE(exclRules.contains(u"ct state new socket cgroupv2 level 1 \"lethe_split\" meta mark set meta mark & 0xffff0000 | 0x4c54"_s));
    EXPECT_TRUE(exclRules.contains(u"meta mark & 0xffff == 0x4c54 oifname != \"lethe0\" masquerade"_s));
    // Named interval sets with auto-merge prevent nft overlapping-element crashes
    EXPECT_TRUE(exclRules.contains(u"set excluded_v4"_s));
    EXPECT_TRUE(exclRules.contains(u"flags interval;\n        auto-merge;"_s));
    EXPECT_TRUE(exclRules.contains(u"set excluded_v6"_s));
    // Forward chain prevents container/VM traffic leaks
    EXPECT_TRUE(exclRules.contains(u"chain forward {\n        type filter hook forward priority filter; policy drop;"_s));

    // Security ordering invariants inside chain output:
    const qsizetype outputPos = exclRules.indexOf(u"chain output {"_s);
    const qsizetype forwardPos = exclRules.indexOf(u"chain forward {"_s);
    ASSERT_GT(outputPos, 0);
    ASSERT_GT(forwardPos, outputPos);
    const QString outputChain = exclRules.mid(outputPos, forwardPos - outputPos);
    // No blanket ct state established,related accept in output chain
    EXPECT_FALSE(outputChain.contains(u"ct state established,related accept"_s));
    // DNS leak reject (53, 853) MUST precede allowLan so router LAN DNS cannot leak
    const qsizetype dnsRejectPos = outputChain.indexOf(u"th dport { 53, 853 } reject"_s);
    const qsizetype lanAcceptPos = outputChain.indexOf(u"192.168.0.0/16"_s);
    ASSERT_GT(dnsRejectPos, 0);
    ASSERT_GT(lanAcceptPos, 0);
    EXPECT_LT(dnsRejectPos, lanAcceptPos);
    // Explicit excluded_v6 accept MUST precede blockIpv6Leaks reject
    const qsizetype exclV6Pos = outputChain.indexOf(u"ip6 daddr @excluded_v6 accept"_s);
    const qsizetype ipv6RejectPos = outputChain.indexOf(u"meta nfproto ipv6 oifname != \"lo\" reject"_s);
    ASSERT_GT(exclV6Pos, 0);
    ASSERT_GT(ipv6RejectPos, 0);
    EXPECT_LT(exclV6Pos, ipv6RejectPos);

    // 2. IncludeOnly mode: apps in lethe_split get 0x4c55, DNS marked BEFORE lo return, DNAT to 1.1.1.1,
    //    tunnel masquerade, portable MSS clamp, and included_v4 leak drop
    lethe::daemon::FirewallContext inclCtx = exclCtx;
    inclCtx.splitMode = lethe::ipc::SplitTunnelMode::IncludeOnly;
    inclCtx.includedCidrs = {u"198.51.100.0/24"_s};
    const QString inclRules = lethe::daemon::FirewallManager::buildNftRuleset(pol, inclCtx);
    EXPECT_TRUE(inclRules.contains(u"table inet lethe_split"_s));
    EXPECT_TRUE(inclRules.contains(u"ct state new socket cgroupv2 level 1 \"lethe_split\" meta mark set meta mark & 0xffff0000 | 0x4c55"_s));
    EXPECT_TRUE(inclRules.contains(u"dnat ip to 1.1.1.1"_s));
    EXPECT_TRUE(inclRules.contains(u"meta mark & 0xffff == 0x4c55 oifname \"lethe0\" masquerade"_s));
    EXPECT_TRUE(inclRules.contains(u"oifname \"lethe0\" tcp flags & (syn | rst) == syn tcp option maxseg size set rt mtu"_s));
    EXPECT_TRUE(inclRules.contains(u"meta mark & 0xffff == 0x4c55 oifname != \"lethe0\" drop"_s));
    EXPECT_TRUE(inclRules.contains(u"ip daddr @included_v4 oifname != \"lethe0\" drop"_s));
    // IncludeOnly DNS marking must appear BEFORE oifname "lo" return (for 127.0.0.53 interception)
    const qsizetype dnsMarkPos = inclRules.indexOf(u"th dport 53 meta mark set"_s);
    const qsizetype loReturnPos = inclRules.indexOf(u"oifname \"lo\" return"_s);
    ASSERT_GT(dnsMarkPos, 0);
    ASSERT_GT(loReturnPos, 0);
    EXPECT_LT(dnsMarkPos, loReturnPos);

    // 3. Strict disconnected lockdown: no tunnel/endpoint accepts, blocks DNS before LAN, policy drop
    lethe::daemon::FirewallContext strictCtx;
    strictCtx.tunnelInterface = u"lethe0"_s;
    strictCtx.tunnelConnected = false;
    strictCtx.splitMode = lethe::ipc::SplitTunnelMode::AllTraffic;
    pol.strictMode = true;
    const QString strictRules = lethe::daemon::FirewallManager::buildNftRuleset(pol, strictCtx);
    EXPECT_FALSE(strictRules.contains(u"table inet lethe_split"_s));
    EXPECT_TRUE(strictRules.contains(u"table inet lethe_guard"_s));
    EXPECT_FALSE(strictRules.contains(u"oifname \"lethe0\" accept"_s));
    EXPECT_TRUE(strictRules.contains(u"th dport { 53, 853 } reject"_s));
    EXPECT_TRUE(strictRules.contains(u"policy drop;"_s));
}

TEST(ProcessScanner, ScansActiveProcessesAndFindsByExecutable) {
    const auto procs = lethe::sys::scanActiveProcesses(true);
    EXPECT_FALSE(procs.isEmpty());
    // Every scanned entry must have an absolute executable path and positive PID count
    for (const auto& p : procs) {
        EXPECT_TRUE(p.executablePath.startsWith(u'/'));
        EXPECT_GT(p.processCount, 0);
        EXPECT_GT(p.samplePid, 0);
    }

    const QString firstExe = procs.first().executablePath;
    const auto matchedPids = lethe::sys::findPidsByExecutablePaths({firstExe});
    EXPECT_FALSE(matchedPids.isEmpty());
}

TEST(NetlinkRoute, PhysicalGatewaySkipsVirtualVpnInterfaces) {
    lethe::daemon::NetlinkRouteManager mgr;
    auto gw = mgr.physicalDefaultGateway(IpFamily::IPv4);
    if (gw.has_value()) {
        EXPECT_GT(gw->ifIndex, 0);
        EXPECT_FALSE(gw->ifName.isEmpty());
        EXPECT_FALSE(gw->ifName.startsWith(u"amn"_s));
        EXPECT_FALSE(gw->ifName.startsWith(u"lethe"_s));
        EXPECT_FALSE(gw->ifName.startsWith(u"wg"_s));
    }
}
