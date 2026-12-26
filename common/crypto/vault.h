#pragma once

#include <QByteArray>
#include <QString>

#include <cstddef>
#include <cstdint>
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

// mlock-backed derived vault key (salt + 32-byte AEAD key) to avoid re-running
// 64 MiB Argon2id on every save while unlocked.
class CachedVaultKey {
public:
    static constexpr size_t kSaltLen = 16;
    static constexpr size_t kKeyLen = 32;

    CachedVaultKey() = default;
    ~CachedVaultKey();

    CachedVaultKey(const CachedVaultKey&) = delete;
    CachedVaultKey& operator=(const CachedVaultKey&) = delete;
    CachedVaultKey(CachedVaultKey&& other) noexcept;
    CachedVaultKey& operator=(CachedVaultKey&& other) noexcept;

    bool isValid() const { return m_key != nullptr; }
    VaultKeyMode mode() const { return m_mode; }
    const unsigned char* salt() const { return m_salt; }
    const unsigned char* key() const { return m_key; }

    void clear();
    bool assign(VaultKeyMode mode, const unsigned char* saltBytes, const unsigned char* keyBytes);

private:
    VaultKeyMode m_mode = VaultKeyMode::MachineBound;
    unsigned char m_salt[kSaltLen]{};
    unsigned char* m_key = nullptr;
};

class VaultCrypto {
public:
    static std::expected<QByteArray, QString> encrypt(
        const QByteArray& plaintext,
        VaultKeyMode mode = VaultKeyMode::MachineBound,
        const QString& passphrase = {});

    static std::expected<QByteArray, QString> encryptWithCachedKey(
        const QByteArray& plaintext,
        const CachedVaultKey& cachedKey);

    static std::expected<CachedVaultKey, QString> deriveNewKey(
        VaultKeyMode mode,
        const QString& passphrase = {});

    static std::expected<QByteArray, QString> decrypt(
        const QByteArray& blob,
        const QString& passphrase = {},
        CachedVaultKey* outCachedKey = nullptr);

    static std::expected<VaultMetadata, QString> inspectHeader(const QByteArray& blob);
    static bool isEncryptedVault(const QByteArray& blob);
};

} // namespace lethe::crypto
