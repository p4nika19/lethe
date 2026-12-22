#pragma once

#include <QByteArray>
#include <QString>

#include <expected>

namespace lethe::crypto {

enum class VaultKeyMode : uint8_t {
    MachineBound = 0,
    PassphraseArgon2 = 1,
};

struct VaultMetadata {
    uint8_t version = 1;
    VaultKeyMode keyMode = VaultKeyMode::MachineBound;
};

class VaultCrypto {
public:
    static std::expected<QByteArray, QString> encrypt(
        const QByteArray& plaintext,
        VaultKeyMode mode = VaultKeyMode::MachineBound,
        const QString& passphrase = {});

    static std::expected<QByteArray, QString> decrypt(
        const QByteArray& blob,
        const QString& passphrase = {});

    static std::expected<VaultMetadata, QString> inspectHeader(const QByteArray& blob);
    static bool isEncryptedVault(const QByteArray& blob);
};

} // namespace lethe::crypto
