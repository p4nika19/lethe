#include "common/crypto/keys.h"
#include "common/protocol/awg_presets.h"
#include "common/protocol/vpn_uri.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

#include <gtest/gtest.h>
#include <zlib.h>

using namespace Qt::StringLiterals;
using namespace lethe::protocol;

namespace {

TunnelConfig makeAwg31Tunnel() {
    auto ckp = lethe::crypto::generateKeyPair();
    auto skp = lethe::crypto::generateKeyPair();
    TunnelConfig cfg;
    cfg.name = u"Zurich Core 3.1"_s;
    cfg.iface.privateKey = ckp->privateKeyB64;
    cfg.iface.addresses = {u"10.8.1.5/32"_s};
    cfg.iface.dnsServers = {u"1.1.1.1"_s, u"9.9.9.9"_s};
    cfg.iface.mtu = 1320;
    cfg.iface.obfuscation = generateRandomizedParams(ProtocolVersion::Awg31);
    cfg.iface.obfuscation.i1 = u"<r 2><b 0x858000010001>"_s;
    cfg.peer.publicKey = skp->publicKeyB64;
    cfg.peer.presharedKey = *lethe::crypto::generateRandomKey32B64();
    cfg.peer.endpointHost = u"198.51.100.88"_s;
    cfg.peer.endpointPort = 51821;
    cfg.peer.allowedIps = {u"0.0.0.0/0"_s, u"::/0"_s};
    cfg.peer.persistentKeepalive = u"25-35"_s;
    return cfg;
}

} // namespace

TEST(VpnUri, EncodeDecodeRoundTripAwg31) {
    const TunnelConfig orig = makeAwg31Tunnel();
    auto uri = encodeVpnUri(orig);
    ASSERT_TRUE(uri.has_value()) << uri.error().toStdString();
    EXPECT_TRUE(isVpnUri(*uri));
    EXPECT_FALSE(uri->contains(u'='));

    auto decoded = decodeVpnUri(*uri);
    ASSERT_TRUE(decoded.has_value()) << decoded.error().toStdString();

    EXPECT_EQ(decoded->name, orig.name);
    EXPECT_EQ(decoded->detectVersion(), ProtocolVersion::Awg31);
    EXPECT_EQ(decoded->iface.privateKey, orig.iface.privateKey);
    EXPECT_EQ(decoded->iface.mtu, orig.iface.mtu);
    EXPECT_EQ(decoded->iface.dnsServers, orig.iface.dnsServers);
    EXPECT_EQ(decoded->iface.obfuscation, orig.iface.obfuscation);
    EXPECT_EQ(decoded->peer.publicKey, orig.peer.publicKey);
    EXPECT_EQ(decoded->peer.presharedKey, orig.peer.presharedKey);
    EXPECT_EQ(decoded->peer.endpointHost, orig.peer.endpointHost);
    EXPECT_EQ(decoded->peer.endpointPort, orig.peer.endpointPort);
    EXPECT_EQ(decoded->peer.persistentKeepalive, orig.peer.persistentKeepalive);
}

TEST(VpnUri, DecodesGatewayFixed0xFFHeaderAndPaddedBase64Url) {
    const TunnelConfig orig = makeAwg31Tunnel();
    auto standardUri = encodeVpnUri(orig);
    ASSERT_TRUE(standardUri.has_value());

    // Decode standard payload, replace first 4 bytes with Gateway v2 magic 0x000000FF, pad Base64URL
    QByteArray raw = QByteArray::fromBase64(
        standardUri->mid(6).toLatin1(), QByteArray::Base64UrlEncoding);
    ASSERT_GT(raw.size(), 10);
    raw[0] = 0x00;
    raw[1] = 0x00;
    raw[2] = 0x00;
    raw[3] = static_cast<char>(0xFF);

    const QString gatewayUri = u"vpn://"_s + QString::fromLatin1(raw.toBase64(QByteArray::Base64UrlEncoding));
    auto decoded = decodeVpnUri(gatewayUri);
    ASSERT_TRUE(decoded.has_value()) << decoded.error().toStdString();
    EXPECT_EQ(decoded->peer.endpointHost, orig.peer.endpointHost);
    EXPECT_EQ(decoded->iface.obfuscation.headerProtectionKey, orig.iface.obfuscation.headerProtectionKey);
}

TEST(VpnUri, RejectsFutureFormatVersion) {
    const QJsonObject obj{{u"format_version"_s, 2}, {u"description"_s, u"Future"_s}};
    const QByteArray raw = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    const QString uri = u"vpn://"_s + QString::fromLatin1(raw.toBase64(QByteArray::Base64UrlEncoding));
    auto res = decodeVpnUri(uri);
    EXPECT_FALSE(res.has_value());
}

TEST(VpnUri, MultiPartQrChunkSplitAndOutOfOrderReassembly) {
    const TunnelConfig orig = makeAwg31Tunnel();
    auto payloads = encodeMultiPartQrPayloads(orig, 120);
    ASSERT_TRUE(payloads.has_value()) << payloads.error().toStdString();
    ASSERT_GT(payloads->size(), 2);

    QList<QrChunk> chunks;
    for (qsizetype i = payloads->size() - 1; i >= 0; --i) {
        auto parsed = decodeQrChunk((*payloads)[i]);
        ASSERT_TRUE(parsed.has_value()) << parsed.error().toStdString();
        chunks.append(*parsed);
    }

    auto reassembled = reassembleMultiPartQr(chunks);
    ASSERT_TRUE(reassembled.has_value()) << reassembled.error().toStdString();
    EXPECT_EQ(reassembled->name, orig.name);
    EXPECT_EQ(reassembled->iface.obfuscation.h1, orig.iface.obfuscation.h1);

    // Missing chunk must fail cleanly
    chunks.removeFirst();
    EXPECT_FALSE(reassembleMultiPartQr(chunks).has_value());

    // Zero total or invalid Base64URL must be rejected strictly
    QrChunk badZero;
    badZero.chunkIndex = 0;
    badZero.totalChunks = 0;
    badZero.payload = "abc";
    EXPECT_FALSE(reassembleMultiPartQr({badZero}).has_value());
    EXPECT_FALSE(decodeVpnUri(u"vpn://not!valid@base64#payload"_s).has_value());
}
