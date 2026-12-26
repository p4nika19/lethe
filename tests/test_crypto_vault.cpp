#include "client/core/managers/diagnostics_manager.h"
#include "client/core/managers/profile_manager.h"
#include "client/core/models/app_settings.h"
#include "common/crypto/keys.h"
#include "common/crypto/vault.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <gtest/gtest.h>

using namespace Qt::StringLiterals;
using namespace lethe::crypto;

TEST(CryptoKeys, Rfc7748Curve25519TestVector) {
    // RFC 7748 Section 6.1 Alice's private scalar -> public key
    const QByteArray privRaw = QByteArray::fromHex(
        "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    const QByteArray expectedPubRaw = QByteArray::fromHex(
        "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");

    const QString privB64 = QString::fromLatin1(privRaw.toBase64());
    const QString expectedPubB64 = QString::fromLatin1(expectedPubRaw.toBase64());

    auto derived = derivePublicKey(privB64);
    ASSERT_TRUE(derived.has_value()) << derived.error().toStdString();
    EXPECT_EQ(*derived, expectedPubB64);
}

TEST(CryptoKeys, KeypairAndHexConversion) {
    auto kp = generateKeyPair();
    ASSERT_TRUE(kp.has_value());
    EXPECT_TRUE(isValidBase64Key(kp->privateKeyB64));
    EXPECT_TRUE(isValidBase64Key(kp->publicKeyB64));

    auto derived = derivePublicKey(kp->privateKeyB64);
    ASSERT_TRUE(derived.has_value());
    EXPECT_EQ(*derived, kp->publicKeyB64);

    auto hex = keyBase64ToHex(kp->publicKeyB64);
    ASSERT_TRUE(hex.has_value());
    EXPECT_EQ(hex->size(), 64);

    auto roundTrip = keyHexToBase64(*hex);
    ASSERT_TRUE(roundTrip.has_value());
    EXPECT_EQ(*roundTrip, kp->publicKeyB64);

    EXPECT_FALSE(isValidBase64Key(u"not-a-valid-key"_s));
    EXPECT_FALSE(keyHexToBase64(u"zzzz"_s).has_value());
}

TEST(VaultCrypto, MachineBoundEncryptDecryptAndTamperDetection) {
    const QByteArray secret = "Sensitive AmneziaWG vault payload";
    auto enc = VaultCrypto::encrypt(secret, VaultKeyMode::MachineBound);
    ASSERT_TRUE(enc.has_value()) << enc.error().toStdString();
    EXPECT_TRUE(VaultCrypto::isEncryptedVault(*enc));

    auto dec = VaultCrypto::decrypt(*enc);
    ASSERT_TRUE(dec.has_value()) << dec.error().toStdString();
    EXPECT_EQ(*dec, secret);

    // Flip one bit in ciphertext -> AEAD Poly1305 tag must reject
    QByteArray tampered = *enc;
    tampered[tampered.size() - 5] = static_cast<char>(
        static_cast<unsigned char>(tampered[tampered.size() - 5]) ^ 0x01U);
    EXPECT_FALSE(VaultCrypto::decrypt(tampered).has_value());

    // Flip one bit in header (AAD) -> AEAD Poly1305 tag must also reject
    QByteArray tamperedHeader = *enc;
    tamperedHeader[6] = static_cast<char>(
        static_cast<unsigned char>(tamperedHeader[6]) ^ 0x01U);
    EXPECT_FALSE(VaultCrypto::decrypt(tamperedHeader).has_value());
}

TEST(VaultCrypto, CachedVaultKeyEncryptDecryptRoundTrip) {
    const QByteArray payload1 = R"({"profiles":[{"name":"First"}]})";
    const QByteArray payload2 = R"({"profiles":[{"name":"Second"}]})";

    auto derived = VaultCrypto::deriveNewKey(VaultKeyMode::PassphraseArgon2, u"cache-secret-42"_s);
    ASSERT_TRUE(derived.has_value()) << derived.error().toStdString();
    EXPECT_TRUE(derived->isValid());

    auto enc1 = VaultCrypto::encryptWithCachedKey(payload1, *derived);
    ASSERT_TRUE(enc1.has_value()) << enc1.error().toStdString();

    CachedVaultKey unlockedKey;
    auto dec1 = VaultCrypto::decrypt(*enc1, u"cache-secret-42"_s, &unlockedKey);
    ASSERT_TRUE(dec1.has_value()) << dec1.error().toStdString();
    EXPECT_EQ(*dec1, payload1);
    EXPECT_TRUE(unlockedKey.isValid());

    // Subsequent saves using unlocked cached key produce valid ciphertext with fresh nonce
    auto enc2 = VaultCrypto::encryptWithCachedKey(payload2, unlockedKey);
    ASSERT_TRUE(enc2.has_value()) << enc2.error().toStdString();
    EXPECT_NE(*enc1, *enc2);

    auto dec2 = VaultCrypto::decrypt(*enc2, u"cache-secret-42"_s);
    ASSERT_TRUE(dec2.has_value()) << dec2.error().toStdString();
    EXPECT_EQ(*dec2, payload2);

    unlockedKey.clear();
    EXPECT_FALSE(unlockedKey.isValid());
}

TEST(VaultCrypto, Argon2idPassphraseRoundTripAndWrongPasswordRejection) {
    const QByteArray secret = R"({"profiles":[{"name":"Swiss"}]})";
    auto enc = VaultCrypto::encrypt(secret, VaultKeyMode::PassphraseArgon2, u"correct-horse-battery"_s);
    ASSERT_TRUE(enc.has_value()) << enc.error().toStdString();

    auto meta = VaultCrypto::inspectHeader(*enc);
    ASSERT_TRUE(meta.has_value());
    EXPECT_EQ(meta->keyMode, VaultKeyMode::PassphraseArgon2);

    EXPECT_FALSE(VaultCrypto::decrypt(*enc, u"wrong-passphrase"_s).has_value());

    auto dec = VaultCrypto::decrypt(*enc, u"correct-horse-battery"_s);
    ASSERT_TRUE(dec.has_value()) << dec.error().toStdString();
    EXPECT_EQ(*dec, secret);
}

TEST(ProfileManager, EncryptedVaultPersistenceLockAndBackup) {
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QString vaultFile = tmp.filePath(u"vault.lthv"_s);
    const QString backupFile = tmp.filePath(u"backup.lthv"_s);

    {
        lethe::core::ProfileManager pm;
        pm.setVaultPath(vaultFile);
        ASSERT_TRUE(pm.load().has_value());
        const auto p = pm.createSampleLabProfile();
        ASSERT_EQ(pm.profiles().size(), 1);
        ASSERT_TRUE(pm.setMasterPassphrase(u"lethe-secret-42"_s).has_value());
        ASSERT_TRUE(pm.exportEncryptedBackup(backupFile, u"backup-pass-99"_s).has_value());
        EXPECT_FALSE(p.id.isEmpty());
    }

    {
        lethe::core::ProfileManager pm2;
        pm2.setVaultPath(vaultFile);
        ASSERT_TRUE(pm2.load().has_value());
        EXPECT_TRUE(pm2.isLocked());
        EXPECT_TRUE(pm2.profiles().isEmpty());

        EXPECT_FALSE(pm2.unlock(u"bad-pass"_s).has_value());
        ASSERT_TRUE(pm2.unlock(u"lethe-secret-42"_s).has_value());
        EXPECT_FALSE(pm2.isLocked());
        ASSERT_EQ(pm2.profiles().size(), 1);
        EXPECT_EQ(pm2.profiles().first().config.detectVersion(), lethe::protocol::ProtocolVersion::Awg31);

        // Lock clears in-memory profiles and requires passphrase again
        EXPECT_TRUE(pm2.lock());
        EXPECT_TRUE(pm2.isLocked());
        EXPECT_TRUE(pm2.profiles().isEmpty());
        ASSERT_TRUE(pm2.unlock(u"lethe-secret-42"_s).has_value());
        ASSERT_EQ(pm2.profiles().size(), 1);
    }

    {
        lethe::core::ProfileManager pm3;
        pm3.setVaultPath(tmp.filePath(u"restored.lthv"_s));
        ASSERT_TRUE(pm3.load().has_value());
        auto count = pm3.importEncryptedBackup(backupFile, u"backup-pass-99"_s);
        ASSERT_TRUE(count.has_value());
        EXPECT_EQ(*count, 1);
    }
}

TEST(ProfileManager, CorruptedVaultRefusesOverwriteAndSupportsBackupReset) {
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QString vaultFile = tmp.filePath(u"vault.lthv"_s);
    const QByteArray corruptedData = "LTHV\x01\x00corrupted-garbage-bytes-1234567890";

    {
        QFile f(vaultFile);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        ASSERT_EQ(f.write(corruptedData), corruptedData.size());
    }

    lethe::core::ProfileManager pm;
    pm.setVaultPath(vaultFile);
    EXPECT_FALSE(pm.load().has_value());
    EXPECT_TRUE(pm.hasLoadError());

    // Saving while loadError is active MUST refuse to overwrite the original file
    EXPECT_FALSE(pm.save().has_value());
    {
        QFile f(vaultFile);
        ASSERT_TRUE(f.open(QIODevice::ReadOnly));
        EXPECT_EQ(f.readAll(), corruptedData);
    }

    // Explicit backup & reset moves unreadable vault to .corrupt-*.bak and creates a clean vault
    ASSERT_TRUE(pm.backupAndResetVault().has_value());
    EXPECT_FALSE(pm.hasLoadError());
    const QStringList backups = QDir(tmp.path()).entryList(
        {u"vault.lthv.corrupt-*.bak"_s}, QDir::Files);
    EXPECT_EQ(backups.size(), 1);
    const auto p = pm.createSampleLabProfile();
    EXPECT_FALSE(p.id.isEmpty());
    ASSERT_TRUE(pm.save().has_value());
}

TEST(AppSettings, ValidationClampingAndRoundTrip) {
    QJsonObject obj;
    obj.insert(u"interfaceName"_s, u"../evil;sh"_s);
    obj.insert(u"handshakeStaleSec"_s, 5);
    obj.insert(u"theme"_s, u"light"_s);
    obj.insert(u"language"_s, u"ru"_s);
    const auto parsed = lethe::core::AppSettings::fromJson(obj);
    EXPECT_EQ(parsed.interfaceName, u"lethe0"_s);
    EXPECT_EQ(parsed.handshakeStaleSec, 60);
    EXPECT_EQ(parsed.theme, u"light"_s);
    EXPECT_EQ(parsed.language, u"ru"_s);

    obj.insert(u"handshakeStaleSec"_s, 99999);
    EXPECT_EQ(lethe::core::AppSettings::fromJson(obj).handshakeStaleSec, 900);

    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QString settingsFile = tmp.filePath(u"settings.json"_s);
    ASSERT_TRUE(parsed.save(settingsFile));
    const auto loaded = lethe::core::AppSettings::load(settingsFile);
    EXPECT_EQ(loaded.interfaceName, parsed.interfaceName);
    EXPECT_EQ(loaded.handshakeStaleSec, parsed.handshakeStaleSec);
    EXPECT_EQ(loaded.theme, parsed.theme);
    EXPECT_EQ(loaded.language, parsed.language);
}

TEST(DiagnosticsPing, ParsesIputilsAndFallbackPingOutputs) {
    const QString iputils = u"PING 198.51.100.42 (198.51.100.42) 56(84) bytes of data.\n"
                             "64 bytes from 198.51.100.42: icmp_seq=1 ttl=56 time=52.8 ms\n"
                             "64 bytes from 198.51.100.42: icmp_seq=2 ttl=56 time=56.0 ms\n"
                             "rtt min/avg/max/mdev = 52.883/54.462/56.041/1.579 ms\n"_s;
    EXPECT_EQ(lethe::core::DiagnosticsManager::parsePingOutputMs(iputils), 54);

    const QString singleLines = u"64 bytes from 1.1.1.1: icmp_seq=1 ttl=56 time=41.2 ms\n"
                                 "64 bytes from 1.1.1.1: icmp_seq=2 ttl=56 time=44.8 ms\n"_s;
    EXPECT_EQ(lethe::core::DiagnosticsManager::parsePingOutputMs(singleLines), 43);

    const QString bsd = u"round-trip min/avg/max/stddev = 11.2/14.6/18.0/2.1 ms\n"_s;
    EXPECT_EQ(lethe::core::DiagnosticsManager::parsePingOutputMs(bsd), 15);

    const QString failed = u"2 packets transmitted, 0 received, 100% packet loss, time 1002ms\n"_s;
    EXPECT_EQ(lethe::core::DiagnosticsManager::parsePingOutputMs(failed), lethe::core::kPingUnknown);
}

TEST(DiagnosticsPing, ProbesLoopbackAndEmitsInPlacePingSignal) {
    const int loopbackMs = lethe::core::DiagnosticsManager::probeHostLatencyMs(u"127.0.0.1"_s, 0);
    // In restricted sandboxes where ICMP ping is blocked, probeHostLatencyMs may return kPingUnreachable
    if (loopbackMs != lethe::core::kPingUnreachable) {
        EXPECT_GE(loopbackMs, 1);
        EXPECT_LT(loopbackMs, 1000);
    }

    EXPECT_EQ(lethe::core::DiagnosticsManager::probeHostLatencyMs(QString{}, 0),
              lethe::core::kPingUnreachable);

    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    lethe::core::ProfileManager pm;
    pm.setVaultPath(tmp.filePath(u"ping_vault.lthv"_s));
    ASSERT_TRUE(pm.load().has_value());
    const auto p = pm.createSampleLabProfile();

    int pingSignals = 0;
    int lastMs = lethe::core::kPingUnknown;
    QObject::connect(&pm, &lethe::core::ProfileManager::profilePingChanged,
                     [&](const QString& id, int ms) {
                         if (id == p.id) {
                             ++pingSignals;
                             lastMs = ms;
                         }
                     });

    pm.updatePing(p.id, lethe::core::kPingInProgress);
    EXPECT_EQ(pingSignals, 1);
    EXPECT_EQ(lastMs, lethe::core::kPingInProgress);

    pm.updatePing(p.id, 47);
    EXPECT_EQ(pingSignals, 2);
    EXPECT_EQ(lastMs, 47);
    const auto found = pm.findById(p.id);
    if (!found.has_value()) {
        FAIL() << "Expected profile to be found";
        return;
    }
    EXPECT_EQ(found->lastPingMs, 47);
}
