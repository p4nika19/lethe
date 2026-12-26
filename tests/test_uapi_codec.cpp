#include "common/crypto/keys.h"
#include "common/protocol/awg_config.h"
#include "common/protocol/awg_presets.h"

#include <gtest/gtest.h>

using namespace Qt::StringLiterals;
using namespace lethe::protocol;

TEST(UapiCodec, SerializesInterfaceAndPeerWithHexKeysAndBoolMapping) {
    auto ckp = lethe::crypto::generateKeyPair();
    auto skp = lethe::crypto::generateKeyPair();
    auto psk = lethe::crypto::generateRandomKey32B64();

    TunnelConfig cfg;
    cfg.iface.privateKey = ckp->privateKeyB64;
    cfg.iface.addresses = {u"10.8.1.2/32"_s};
    cfg.iface.obfuscation = generateRandomizedParams(ProtocolVersion::Awg31);
    cfg.iface.obfuscation.randomTrailers = u"on"_s;
    cfg.iface.obfuscation.disableCookies = u"off"_s;
    cfg.peer.publicKey = skp->publicKeyB64;
    cfg.peer.presharedKey = *psk;
    cfg.peer.endpointHost = u"vpn.example.net"_s;
    cfg.peer.endpointPort = 55424;
    cfg.peer.allowedIps = {u"0.0.0.0/0"_s, u"::/0"_s};
    cfg.peer.persistentKeepalive = u"25-35"_s;

    auto ifaceCmd = serializeUapiInterface(cfg, true);
    ASSERT_TRUE(ifaceCmd.has_value()) << ifaceCmd.error().toStdString();
    EXPECT_TRUE(ifaceCmd->startsWith("set=1\n"));
    EXPECT_TRUE(ifaceCmd->endsWith("\n\n"));

    const QString privHex = *lethe::crypto::keyBase64ToHex(ckp->privateKeyB64);
    const QString hpkHex = *lethe::crypto::keyBase64ToHex(cfg.iface.obfuscation.headerProtectionKey);
    EXPECT_TRUE(ifaceCmd->contains((u"private_key="_s + privHex).toLatin1()));
    EXPECT_TRUE(ifaceCmd->contains((u"header_protection_key="_s + hpkHex).toLatin1()));
    EXPECT_TRUE(ifaceCmd->contains("random_trailers=1\n"));
    EXPECT_TRUE(ifaceCmd->contains("disable_cookies=0\n"));

    auto peerCmd = serializeUapiPeer(cfg, u"198.51.100.20"_s);
    ASSERT_TRUE(peerCmd.has_value()) << peerCmd.error().toStdString();
    EXPECT_TRUE(peerCmd->contains("endpoint=198.51.100.20:55424\n"));
    EXPECT_TRUE(peerCmd->contains("persistent_keepalive_interval=25-35\n"));
    EXPECT_TRUE(peerCmd->contains("allowed_ip=0.0.0.0/0\n"));
    EXPECT_TRUE(peerCmd->contains("allowed_ip=::/0\n"));
    EXPECT_TRUE(peerCmd->endsWith("\n\n"));

    auto rmCmd = serializeUapiRemovePeer(skp->publicKeyB64);
    ASSERT_TRUE(rmCmd.has_value());
    EXPECT_TRUE(rmCmd->contains("remove=true\n"));
}

TEST(UapiCodec, ParsesGetResponseStatsAndHandshakeTimestamp) {
    auto skp = lethe::crypto::generateKeyPair();
    const QString pubHex = *lethe::crypto::keyBase64ToHex(skp->publicKeyB64);

    const QByteArray raw =
        "listen_port=51820\n"
        "public_key=" + pubHex.toLatin1() + "\n"
        "endpoint=198.51.100.42:55424\n"
        "rx_bytes=1234567\n"
        "tx_bytes=765432\n"
        "last_handshake_time_sec=1700000000\n"
        "last_handshake_time_nsec=250000000\n"
        "allowed_ip=0.0.0.0/0\n"
        "errno=0\n\n";

    auto parsed = parseUapiStatus(raw);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().toStdString();
    EXPECT_EQ(parsed->errCode, 0);
    EXPECT_EQ(parsed->listenPort, 51820);
    ASSERT_EQ(parsed->peers.size(), 1);
    EXPECT_EQ(parsed->peers[0].publicKeyB64, skp->publicKeyB64);
    EXPECT_EQ(parsed->peers[0].rxBytes, 1234567ULL);
    EXPECT_EQ(parsed->peers[0].txBytes, 765432ULL);
    EXPECT_EQ(parsed->peers[0].lastHandshakeMs, 1700000000250LL);

    // Missing errno= terminator or malformed errno must fail cleanly; non-zero errno is preserved in errCode
    EXPECT_FALSE(parseUapiStatus("listen_port=51820\n\n").has_value());
    EXPECT_FALSE(parseUapiStatus("errno=notanumber\n\n").has_value());
    auto errStatus = parseUapiStatus("errno=22\n\n");
    ASSERT_TRUE(errStatus.has_value());
    EXPECT_EQ(errStatus->errCode, 22);
}

TEST(UapiCodec, RejectsNewlineInjectionAndNormalizesRanges) {
    auto ckp = lethe::crypto::generateKeyPair();
    auto skp = lethe::crypto::generateKeyPair();

    TunnelConfig cfg;
    cfg.iface.privateKey = ckp->privateKeyB64;
    cfg.iface.addresses = {u"10.8.1.2/32"_s};
    cfg.iface.obfuscation.h1 = u" 100000 - 200000 "_s;
    cfg.peer.publicKey = skp->publicKeyB64;
    cfg.peer.endpointHost = u"198.51.100.20"_s;
    cfg.peer.endpointPort = 55424;
    cfg.peer.allowedIps = {u"0.0.0.0/0"_s};
    cfg.peer.persistentKeepalive = u" 25 - 35 "_s;

    auto okIface = serializeUapiInterface(cfg, true);
    ASSERT_TRUE(okIface.has_value()) << okIface.error().toStdString();
    EXPECT_TRUE(okIface->contains("h1=100000-200000\n"));

    auto okPeer = serializeUapiPeer(cfg, u"198.51.100.20"_s);
    ASSERT_TRUE(okPeer.has_value()) << okPeer.error().toStdString();
    EXPECT_TRUE(okPeer->contains("persistent_keepalive_interval=25-35\n"));

    // Newline injection in H1, I1, keepalive, endpoint, or AllowedIPs must be rejected
    TunnelConfig badH1 = cfg;
    badH1.iface.obfuscation.h1 = u"1000\nfwmark=0"_s;
    EXPECT_FALSE(serializeUapiInterface(badH1, true).has_value());

    TunnelConfig badI1 = cfg;
    badI1.iface.obfuscation.i1 = u"<r 8>\nprivate_key=deadbeef"_s;
    EXPECT_FALSE(serializeUapiInterface(badI1, true).has_value());

    TunnelConfig badKa = cfg;
    badKa.peer.persistentKeepalive = u"25\nremove=true"_s;
    EXPECT_FALSE(serializeUapiPeer(badKa, u"198.51.100.20"_s).has_value());

    EXPECT_FALSE(serializeUapiPeer(cfg, u"198.51.100.20\nremove=true"_s).has_value());

    TunnelConfig badAllowed = cfg;
    badAllowed.peer.allowedIps = {u"0.0.0.0/0\nremove=true"_s};
    EXPECT_FALSE(serializeUapiPeer(badAllowed, u"198.51.100.20"_s).has_value());
}
