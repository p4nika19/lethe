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
    exclCtx.excludedCidrs = {u"192.0.2.0/24"_s};
    exclCtx.appCgroups = {u"user.slice/user-1000.slice/app-firefox.slice"_s};
    exclCtx.splitMode = lethe::ipc::SplitTunnelMode::ExcludeListed;
    exclCtx.hasProcessSplitCgroup = true;
    exclCtx.tunnelConnected = true;

    const QString exclRules = lethe::daemon::FirewallManager::buildNftRuleset(pol, exclCtx);
    EXPECT_TRUE(exclRules.contains(u"table inet lethe_guard"_s));
    EXPECT_TRUE(exclRules.contains(u"table inet lethe_split"_s));
    EXPECT_TRUE(exclRules.contains(u"policy drop;"_s));
    EXPECT_TRUE(exclRules.contains(u"meta mark & 0xffff == 0xca6c accept"_s));
    EXPECT_TRUE(exclRules.contains(u"meta mark & 0xffff == 0x4c54 accept"_s));
    EXPECT_TRUE(exclRules.contains(u"ip daddr 198.51.100.42 udp dport 55424 accept"_s));
    EXPECT_TRUE(exclRules.contains(u"oifname \"lethe0\" accept"_s));
    EXPECT_TRUE(exclRules.contains(u"meta nfproto ipv6 oifname != \"lo\" reject"_s));
    EXPECT_TRUE(exclRules.contains(u"socket cgroupv2 level 1 \"lethe_split\" meta mark set meta mark & 0xffff0000 | 0x4c54"_s));
    EXPECT_TRUE(exclRules.contains(u"meta mark & 0xffff == 0x4c54 oifname != \"lethe0\" masquerade"_s));

    // 2. IncludeOnly mode: apps in lethe_split get 0x4c55, DNS DNAT to 1.1.1.1, tunnel masquerade, and MSS clamp
    lethe::daemon::FirewallContext inclCtx = exclCtx;
    inclCtx.splitMode = lethe::ipc::SplitTunnelMode::IncludeOnly;
    const QString inclRules = lethe::daemon::FirewallManager::buildNftRuleset(pol, inclCtx);
    EXPECT_TRUE(inclRules.contains(u"table inet lethe_split"_s));
    EXPECT_TRUE(inclRules.contains(u"socket cgroupv2 level 1 \"lethe_split\" meta mark set meta mark & 0xffff0000 | 0x4c55"_s));
    EXPECT_TRUE(inclRules.contains(u"dnat ip to 1.1.1.1"_s));
    EXPECT_TRUE(inclRules.contains(u"meta mark & 0xffff == 0x4c55 oifname \"lethe0\" masquerade"_s));
    EXPECT_TRUE(inclRules.contains(u"oifname \"lethe0\" tcp flags syn / syn,rst tcp option maxseg size set rt mtu"_s));
    EXPECT_TRUE(inclRules.contains(u"meta mark & 0xffff == 0x4c55 oifname != \"lethe0\" drop"_s));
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
        EXPECT_FALSE(gw->gateway.isNull());
        EXPECT_FALSE(gw->ifName.startsWith(u"amn"_s));
        EXPECT_FALSE(gw->ifName.startsWith(u"lethe"_s));
        EXPECT_FALSE(gw->ifName.startsWith(u"wg"_s));
    }
}
