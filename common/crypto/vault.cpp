#include "common/crypto/vault.h"
#include "common/crypto/keys.h"

#include <QFile>
#include <QSysInfo>

#include <sodium.h>
#include <unistd.h>

#include <array>
#include <cstring>

namespace lethe::crypto {

using namespace Qt::StringLiterals;

namespace {

constexpr std::array<char, 4> kMagic = {'L', 'T', 'H', 'V'};
constexpr uint8_t kFormatVersion = 1;
constexpr qsizetype kSaltBytes = crypto_pwhash_SALTBYTES;
constexpr qsizetype kNonceBytes = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
constexpr qsizetype kKeyBytes = crypto_aead_xchacha20poly1305_ietf_KEYBYTES;
constexpr qsizetype kHeaderSize = 4 + 1 + 1 + kSaltBytes + kNonceBytes;

static_assert(CachedVaultKey::kSaltLen == static_cast<size_t>(kSaltBytes));
static_assert(CachedVaultKey::kKeyLen == static_cast<size_t>(kKeyBytes));

std::expected<QByteArray, QString> encryptWithRawKey(
    const QByteArray& plaintext,
    VaultKeyMode mode,
    const unsigned char* salt,
    const unsigned char* keyBytes) {
    std::array<unsigned char, kNonceBytes> nonce{};
    randombytes_buf(nonce.data(), nonce.size());

    QByteArray header;
    header.reserve(kHeaderSize);
    header.append(kMagic.data(), static_cast<qsizetype>(kMagic.size()));
    header.append(static_cast<char>(kFormatVersion));
    header.append(static_cast<char>(static_cast<uint8_t>(mode)));
    header.append(reinterpret_cast<const char*>(salt), kSaltBytes);
    header.append(reinterpret_cast<const char*>(nonce.data()), kNonceBytes);

    QByteArray out;
    out.resize(kHeaderSize + plaintext.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES);
    std::memcpy(out.data(), header.constData(), static_cast<size_t>(kHeaderSize));

    unsigned long long cipherLen = 0;
    const int rc = crypto_aead_xchacha20poly1305_ietf_encrypt(
        reinterpret_cast<unsigned char*>(out.data() + kHeaderSize),
        &cipherLen,
        reinterpret_cast<const unsigned char*>(plaintext.constData()),
        static_cast<unsigned long long>(plaintext.size()),
        reinterpret_cast<const unsigned char*>(header.constData()),
        static_cast<unsigned long long>(header.size()),
        nullptr,
        nonce.data(),
        keyBytes);

    if (rc != 0) {
        return std::unexpected(u"Vault encryption failed"_s);
    }

    out.resize(kHeaderSize + static_cast<qsizetype>(cipherLen));
    return out;
}

QByteArray machineBindingMaterial() {
    QByteArray material = QSysInfo::machineUniqueId();
    if (material.isEmpty()) {
        QFile f(u"/etc/machine-id"_s);
        if (f.open(QIODevice::ReadOnly)) {
            material = f.readAll().trimmed();
        }
    }
    if (material.isEmpty()) {
        material = QSysInfo::machineHostName().toUtf8();
    }
    material += ':';
    material += QByteArray::number(static_cast<qulonglong>(::getuid()));
    material += ":lethe-vault-v1";
    return material;
}

std::expected<std::array<unsigned char, kKeyBytes>, QString> deriveKey(
    VaultKeyMode mode,
    const unsigned char* salt,
    const QString& passphrase) {
    std::array<unsigned char, kKeyBytes> key{};

    if (mode == VaultKeyMode::MachineBound) {
        QByteArray material = machineBindingMaterial();
        crypto_generichash_state state;
        crypto_generichash_init(&state, nullptr, 0, key.size());
        crypto_generichash_update(&state, salt, kSaltBytes);
        crypto_generichash_update(&state,
                                  reinterpret_cast<const unsigned char*>(material.constData()),
                                  static_cast<unsigned long long>(material.size()));
        crypto_generichash_final(&state, key.data(), key.size());
        secureWipe(material);
        return key;
    }

    if (passphrase.isEmpty()) {
        return std::unexpected(u"Passphrase is required to unlock this vault"_s);
    }

    QByteArray pwBytes = passphrase.toUtf8();
    const int rc = crypto_pwhash(
        key.data(), key.size(),
        pwBytes.constData(), static_cast<unsigned long long>(pwBytes.size()),
        salt,
        crypto_pwhash_OPSLIMIT_INTERACTIVE,
        crypto_pwhash_MEMLIMIT_INTERACTIVE,
        crypto_pwhash_ALG_ARGON2ID13);
    secureWipe(pwBytes);

    if (rc != 0) {
        sodium_memzero(key.data(), key.size());
        return std::unexpected(u"Argon2id key derivation failed (insufficient memory)"_s);
    }
    return key;
}

} // namespace

CachedVaultKey::~CachedVaultKey() {
    clear();
}

CachedVaultKey::CachedVaultKey(CachedVaultKey&& other) noexcept
    : m_mode(other.m_mode), m_key(other.m_key) {
    std::memcpy(m_salt, other.m_salt, kSaltLen);
    sodium_memzero(other.m_salt, kSaltLen);
    other.m_key = nullptr;
}

CachedVaultKey& CachedVaultKey::operator=(CachedVaultKey&& other) noexcept {
    if (this != &other) {
        clear();
        m_mode = other.m_mode;
        m_key = other.m_key;
        std::memcpy(m_salt, other.m_salt, kSaltLen);
        sodium_memzero(other.m_salt, kSaltLen);
        other.m_key = nullptr;
    }
    return *this;
}

void CachedVaultKey::clear() {
    if (m_key != nullptr) {
        sodium_free(m_key);
        m_key = nullptr;
    }
    sodium_memzero(m_salt, kSaltLen);
    m_mode = VaultKeyMode::MachineBound;
}

bool CachedVaultKey::assign(VaultKeyMode mode, const unsigned char* saltBytes, const unsigned char* keyBytes) {
    clear();
    if (!ensureInitialized() || !saltBytes || !keyBytes) {
        return false;
    }
    auto* buf = static_cast<unsigned char*>(sodium_malloc(kKeyLen));
    if (!buf) {
        return false;
    }
    std::memcpy(buf, keyBytes, kKeyLen);
    (void)sodium_mprotect_readonly(buf);
    std::memcpy(m_salt, saltBytes, kSaltLen);
    m_mode = mode;
    m_key = buf;
    return true;
}

bool VaultCrypto::isEncryptedVault(const QByteArray& blob) {
    return blob.size() >= kHeaderSize
        && std::memcmp(blob.constData(), kMagic.data(), kMagic.size()) == 0;
}

std::expected<VaultMetadata, QString> VaultCrypto::inspectHeader(const QByteArray& blob) {
    if (!isEncryptedVault(blob)) {
        return std::unexpected(u"Not a valid Lethe encrypted vault file"_s);
    }
    const auto version = static_cast<uint8_t>(blob[4]);
    const auto modeByte = static_cast<uint8_t>(blob[5]);
    if (version != kFormatVersion) {
        return std::unexpected(u"Unsupported vault format version: %1"_s.arg(version));
    }
    if (modeByte > 1) {
        return std::unexpected(u"Unsupported vault key mode"_s);
    }
    return VaultMetadata{version, static_cast<VaultKeyMode>(modeByte)};
}

std::expected<CachedVaultKey, QString> VaultCrypto::deriveNewKey(
    VaultKeyMode mode,
    const QString& passphrase) {
    if (!ensureInitialized()) {
        return std::unexpected(u"libsodium initialization failed"_s);
    }

    std::array<unsigned char, kSaltBytes> salt{};
    randombytes_buf(salt.data(), salt.size());

    auto key = deriveKey(mode, salt.data(), passphrase);
    if (!key) {
        return std::unexpected(key.error());
    }

    CachedVaultKey cached;
    const bool ok = cached.assign(mode, salt.data(), key->data());
    sodium_memzero(key->data(), key->size());
    if (!ok) {
        return std::unexpected(u"Failed to allocate secure memory for vault key"_s);
    }
    return cached;
}

std::expected<QByteArray, QString> VaultCrypto::encrypt(
    const QByteArray& plaintext,
    VaultKeyMode mode,
    const QString& passphrase) {
    if (!ensureInitialized()) {
        return std::unexpected(u"libsodium initialization failed"_s);
    }

    std::array<unsigned char, kSaltBytes> salt{};
    randombytes_buf(salt.data(), salt.size());

    auto key = deriveKey(mode, salt.data(), passphrase);
    if (!key) {
        return std::unexpected(key.error());
    }

    auto out = encryptWithRawKey(plaintext, mode, salt.data(), key->data());
    sodium_memzero(key->data(), key->size());
    return out;
}

std::expected<QByteArray, QString> VaultCrypto::encryptWithCachedKey(
    const QByteArray& plaintext,
    const CachedVaultKey& cachedKey) {
    if (!ensureInitialized()) {
        return std::unexpected(u"libsodium initialization failed"_s);
    }
    if (!cachedKey.isValid()) {
        return std::unexpected(u"Vault encryption key is not initialized"_s);
    }
    return encryptWithRawKey(plaintext, cachedKey.mode(), cachedKey.salt(), cachedKey.key());
}

std::expected<QByteArray, QString> VaultCrypto::decrypt(
    const QByteArray& blob,
    const QString& passphrase,
    CachedVaultKey* outCachedKey) {
    if (!ensureInitialized()) {
        return std::unexpected(u"libsodium initialization failed"_s);
    }

    auto meta = inspectHeader(blob);
    if (!meta) {
        return std::unexpected(meta.error());
    }

    const qsizetype cipherLen = blob.size() - kHeaderSize;
    if (cipherLen < crypto_aead_xchacha20poly1305_ietf_ABYTES) {
        return std::unexpected(u"Truncated vault payload"_s);
    }

    const auto* salt = reinterpret_cast<const unsigned char*>(blob.constData() + 6);
    const auto* nonce = reinterpret_cast<const unsigned char*>(blob.constData() + 6 + kSaltBytes);

    auto key = deriveKey(meta->keyMode, salt, passphrase);
    if (!key) {
        return std::unexpected(key.error());
    }

    QByteArray plaintext;
    plaintext.resize(cipherLen - crypto_aead_xchacha20poly1305_ietf_ABYTES);

    unsigned long long plainLen = 0;
    const int rc = crypto_aead_xchacha20poly1305_ietf_decrypt(
        reinterpret_cast<unsigned char*>(plaintext.data()),
        &plainLen,
        nullptr,
        reinterpret_cast<const unsigned char*>(blob.constData() + kHeaderSize),
        static_cast<unsigned long long>(cipherLen),
        reinterpret_cast<const unsigned char*>(blob.constData()),
        static_cast<unsigned long long>(kHeaderSize),
        nonce,
        key->data());

    if (rc != 0) {
        sodium_memzero(key->data(), key->size());
        secureWipe(plaintext);
        return std::unexpected(
            meta->keyMode == VaultKeyMode::PassphraseArgon2
                ? u"Invalid vault passphrase or corrupted vault data"_s
                : u"Vault authentication failed (tampered data or machine mismatch)"_s);
    }

    if (outCachedKey) {
        (void)outCachedKey->assign(meta->keyMode, salt, key->data());
    }
    sodium_memzero(key->data(), key->size());

    plaintext.resize(static_cast<qsizetype>(plainLen));
    return plaintext;
}

} // namespace lethe::crypto
