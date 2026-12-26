#include "common/crypto/keys.h"
#include "common/logging/logger.h"
#include "common/protocol/awg_config.h"
#include "common/protocol/awg_presets.h"

#include <gtest/gtest.h>

using namespace Qt::StringLiterals;
using namespace lethe::protocol;

namespace {

TunnelConfig makeBaseValidConfig() {
    auto ckp = lethe::crypto::generateKeyPair();
    auto skp = lethe::crypto::generateKeyPair();
    TunnelConfig cfg;
    cfg.name = u"Unit Test Tunnel"_s;
    cfg.iface.privateKey = ckp->privateKeyB64;
    cfg.iface.addresses = {u"10.8.1.2/32"_s};
    cfg.iface.dnsServers = {u"1.1.1.1"_s, u"9.9.9.9"_s};
    cfg.iface.mtu = 1376;
    cfg.peer.publicKey = skp->publicKeyB64;
    cfg.peer.endpointHost = u"203.0.113.10"_s;
    cfg.peer.endpointPort = 55424;
    cfg.peer.allowedIps = {u"0.0.0.0/0"_s, u"::/0"_s};
    cfg.peer.persistentKeepalive = u"25"_s;
    return cfg;
}

} // namespace

TEST(AwgProtocol, VersionDetectionAllGenerations) {
    TunnelConfig cfg = makeBaseValidConfig();
    EXPECT_EQ(cfg.detectVersion(), ProtocolVersion::WireGuard);

    cfg.iface.obfuscation.jc = 4;
    cfg.iface.obfuscation.s1 = 20;
    cfg.iface.obfuscation.s2 = 30;
    cfg.iface.obfuscation.h1 = u"100001"_s;
    cfg.iface.obfuscation.h2 = u"200002"_s;
    cfg.iface.obfuscation.h3 = u"300003"_s;
    cfg.iface.obfuscation.h4 = u"400004"_s;
    EXPECT_EQ(cfg.detectVersion(), ProtocolVersion::Awg10);

    cfg.iface.obfuscation.i1 = u"<b 0xc70000000108><r 8><t>"_s;
    EXPECT_EQ(cfg.detectVersion(), ProtocolVersion::Awg15);

    cfg.iface.obfuscation.s3 = 18;
    cfg.iface.obfuscation.s4 = 12;
    cfg.iface.obfuscation.h1 = u"100000-150000"_s;
    EXPECT_EQ(cfg.detectVersion(), ProtocolVersion::Awg20);

    cfg.iface.obfuscation.headerProtectionKey = *lethe::crypto::generateRandomKey32B64();
    cfg.iface.obfuscation.contentPaddingAddition = u"10-100"_s;
    cfg.iface.obfuscation.randomTrailers = u"on"_s;
    EXPECT_EQ(cfg.detectVersion(), ProtocolVersion::Awg31);
}

TEST(AwgProtocol, ConfSerializeParseRoundTripAwg31) {
    TunnelConfig orig = makeBaseValidConfig();
    orig.iface.obfuscation = generateRandomizedParams(ProtocolVersion::Awg31);
    orig.iface.obfuscation.i1 = u"<r 2><b 0x858000010001><c><t>"_s;
    orig.peer.presharedKey = *lethe::crypto::generateRandomKey32B64();
    orig.peer.persistentKeepalive = u"25-35"_s;

    const QString conf = serializeWgConf(orig);
    auto parsed = parseWgConf(conf, orig.name);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().toStdString();

    EXPECT_EQ(parsed->detectVersion(), ProtocolVersion::Awg31);
    EXPECT_EQ(parsed->iface.privateKey, orig.iface.privateKey);
    EXPECT_EQ(parsed->iface.addresses, orig.iface.addresses);
    EXPECT_EQ(parsed->iface.dnsServers, orig.iface.dnsServers);
    EXPECT_EQ(parsed->iface.mtu, orig.iface.mtu);
    EXPECT_EQ(parsed->iface.obfuscation, orig.iface.obfuscation);
    EXPECT_EQ(parsed->peer.publicKey, orig.peer.publicKey);
    EXPECT_EQ(parsed->peer.presharedKey, orig.peer.presharedKey);
    EXPECT_EQ(parsed->peer.endpointHost, orig.peer.endpointHost);
    EXPECT_EQ(parsed->peer.endpointPort, orig.peer.endpointPort);
    EXPECT_EQ(parsed->peer.persistentKeepalive, orig.peer.persistentKeepalive);
    EXPECT_TRUE(parsed->validate().valid);
}

TEST(AwgProtocol, DetectsS1S4PacketSizeCollision) {
    TunnelConfig cfg = makeBaseValidConfig();
    // 148 + S1(10) = 158; 92 + S2(66) = 158 -> MUST fail validation!
    cfg.iface.obfuscation.s1 = 10;
    cfg.iface.obfuscation.s2 = 66;
    const auto rep = cfg.validate();
    EXPECT_FALSE(rep.valid);
    EXPECT_TRUE(rep.anatomy.hasSizeCollision);
}

TEST(AwgProtocol, DetectsOverlappingMagicHeaderRanges) {
    TunnelConfig cfg = makeBaseValidConfig();
    cfg.iface.obfuscation.h1 = u"1000-2000"_s;
    cfg.iface.obfuscation.h2 = u"1999-3000"_s;
    cfg.iface.obfuscation.h3 = u"5000-6000"_s;
    cfg.iface.obfuscation.h4 = u"7000-8000"_s;
    const auto rep = cfg.validate();
    EXPECT_FALSE(rep.valid);
}

TEST(AwgProtocol, RejectsJminGreaterThanJmax) {
    TunnelConfig cfg = makeBaseValidConfig();
    cfg.iface.obfuscation.jc = 4;
    cfg.iface.obfuscation.jmin = 80;
    cfg.iface.obfuscation.jmax = 40;
    EXPECT_FALSE(cfg.validate().valid);
}

TEST(AwgProtocol, CpsSignatureValidator) {
    const auto ok = inspectCpsSignature(u"<b 0xc70000000108><r 8><c><t><rc 12><rd 4>"_s);
    EXPECT_TRUE(ok.valid);
    EXPECT_EQ(ok.tokenCount, 6);
    EXPECT_EQ(ok.estimatedBytes, 6 + 8 + 4 + 4 + 12 + 4);

    EXPECT_FALSE(inspectCpsSignature(u"<b 0x123>"_s).valid);       // odd hex length
    EXPECT_FALSE(inspectCpsSignature(u"<b 1234>"_s).valid);        // missing 0x
    EXPECT_FALSE(inspectCpsSignature(u"<x 4>"_s).valid);           // unknown tag
    EXPECT_FALSE(inspectCpsSignature(u"<r 0>"_s).valid);           // zero length
    EXPECT_FALSE(inspectCpsSignature(u"<r 10"_s).valid);           // unclosed
}

TEST(AwgProtocol, SmartRandomizerAlwaysProducesValidCollisionFreeConfigs) {
    for (int i = 0; i < 50; ++i) {
        TunnelConfig cfg = makeBaseValidConfig();
        cfg.iface.obfuscation = generateRandomizedParams(ProtocolVersion::Awg31);
        const auto rep = cfg.validate();
        ASSERT_TRUE(rep.valid) << rep.errorMessages().join(u"; "_s).toStdString();
        EXPECT_FALSE(rep.anatomy.hasSizeCollision);
        EXPECT_EQ(rep.detectedVersion, ProtocolVersion::Awg31);
    }
}

TEST(AwgProtocol, RejectsMultiPeerConfAndControlCharacters) {
    TunnelConfig orig = makeBaseValidConfig();
    const QString singleConf = serializeWgConf(orig);
    const QString multiPeerConf = singleConf
        + u"\n[Peer]\nPublicKey = %1\nEndpoint = 198.51.100.2:51820\nAllowedIPs = 10.0.0.0/8\n"_s
              .arg(orig.peer.publicKey);
    EXPECT_FALSE(parseWgConf(multiPeerConf).has_value());

    // Control characters rejected in ranges, CPS, and config validation
    EXPECT_FALSE(RangeValue::parse(u"100\n200"_s).has_value());
    EXPECT_FALSE(inspectCpsSignature(u"<r 8>\nfwmark=0"_s).valid);
    TunnelConfig injected = makeBaseValidConfig();
    injected.iface.obfuscation.h1 = u"10000\nfwmark=0"_s;
    EXPECT_FALSE(injected.validate().valid);

    // Explicitly disabled boolean options must not trigger AWG version detection
    TunnelConfig vanilla = makeBaseValidConfig();
    vanilla.iface.obfuscation.randomTrailers = u"off"_s;
    vanilla.iface.obfuscation.disableCookies = u"off"_s;
    EXPECT_FALSE(vanilla.iface.obfuscation.hasAnyAwgParams());
    EXPECT_EQ(vanilla.detectVersion(), ProtocolVersion::WireGuard);
}

TEST(Logging, RedactsKeysAndVpnUris) {
    auto kp = lethe::crypto::generateKeyPair();
    const QString msg = u"PrivateKey = %1 vpn://abcDEF_12345-xyz key=%2"_s
                            .arg(kp->privateKeyB64, kp->publicKeyB64);
    const QString redacted = lethe::log::redactSecrets(msg);
    EXPECT_FALSE(redacted.contains(kp->privateKeyB64));
    EXPECT_FALSE(redacted.contains(u"abcDEF_12345"_s));
    EXPECT_TRUE(redacted.contains(u"[REDACTED]"_s));
}
