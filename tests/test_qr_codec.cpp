#include "client/core/import_export/config_importer.h"
#include "client/core/import_export/qr_codec.h"
#include "common/crypto/keys.h"
#include "common/protocol/awg_presets.h"
#include "common/protocol/vpn_uri.h"

#include <QTemporaryDir>

#include <gtest/gtest.h>

using namespace Qt::StringLiterals;
using namespace lethe::core;

TEST(QrCodec, EncodeWithLibqrencodeAndDecodeWithZxingRoundTrip) {
    auto ckp = lethe::crypto::generateKeyPair();
    auto skp = lethe::crypto::generateKeyPair();

    lethe::protocol::TunnelConfig cfg;
    cfg.name = u"QR Roundtrip AWG 3.1"_s;
    cfg.iface.privateKey = ckp->privateKeyB64;
    cfg.iface.addresses = {u"10.8.2.9/32"_s};
    cfg.iface.dnsServers = {u"1.1.1.1"_s};
    cfg.iface.mtu = 1320;
    cfg.iface.obfuscation = lethe::protocol::generateRandomizedParams(
        lethe::protocol::ProtocolVersion::Awg31);
    cfg.peer.publicKey = skp->publicKeyB64;
    cfg.peer.endpointHost = u"203.0.113.55"_s;
    cfg.peer.endpointPort = 55424;
    cfg.peer.persistentKeepalive = u"25-35"_s;

    // 1. Round-trip via vpn:// QR PNG file
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QString qrPng = tmp.filePath(u"tunnel_qr.png"_s);
    ASSERT_TRUE(ConfigImporter::exportToQrPngFile(cfg, true, qrPng).has_value());

    auto imported = ConfigImporter::importFromFile(qrPng);
    ASSERT_TRUE(imported.has_value()) << imported.error().toStdString();
    EXPECT_EQ(imported->format, ImportFormat::QrImage);
    EXPECT_EQ(imported->config.name, cfg.name);
    EXPECT_EQ(imported->config.iface.privateKey, cfg.iface.privateKey);
    EXPECT_EQ(imported->config.iface.obfuscation.headerProtectionKey,
              cfg.iface.obfuscation.headerProtectionKey);
    EXPECT_EQ(imported->config.peer.endpointHost, cfg.peer.endpointHost);

    // 2. Round-trip via raw .conf QImage directly
    const QString confText = lethe::protocol::serializeWgConf(cfg);
    auto qrImg = QrCodec::encode(confText, 8, 4);
    ASSERT_TRUE(qrImg.has_value()) << qrImg.error().toStdString();
    auto importedConf = ConfigImporter::importFromQrImage(*qrImg);
    ASSERT_TRUE(importedConf.has_value()) << importedConf.error().toStdString();
    EXPECT_EQ(importedConf->config.iface.obfuscation.h1, cfg.iface.obfuscation.h1);
    EXPECT_EQ(importedConf->config.peer.publicKey, cfg.peer.publicKey);

    // 3. Transparent-background QR PNG (alpha=0 for white modules) must decode cleanly
    QImage alphaQr = qrImg->convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < alphaQr.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(alphaQr.scanLine(y));
        for (int x = 0; x < alphaQr.width(); ++x) {
            if (qGray(row[x]) > 128) {
                row[x] = qRgba(0, 0, 0, 0);
            }
        }
    }
    auto decodedAlpha = QrCodec::decode(alphaQr);
    ASSERT_TRUE(decodedAlpha.has_value()) << decodedAlpha.error().toStdString();
    EXPECT_EQ(*decodedAlpha, confText);

    // 4. High-capacity payload (~2200 bytes) succeeds via automatic ECLEVEL_L fallback
    const QString bigPayload(2200, u'A');
    auto bigQr = QrCodec::encode(bigPayload, 4, 4);
    ASSERT_TRUE(bigQr.has_value()) << bigQr.error().toStdString();
    auto decodedBig = QrCodec::decode(*bigQr);
    ASSERT_TRUE(decodedBig.has_value()) << decodedBig.error().toStdString();
    EXPECT_EQ(*decodedBig, bigPayload);
}
