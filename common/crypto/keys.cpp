#include "common/crypto/keys.h"

#include <sodium.h>

#include <array>
#include <mutex>

namespace lethe::crypto {

using namespace Qt::StringLiterals;

namespace {

constexpr qsizetype kKeyBytes = 32;

} // namespace

bool ensureInitialized() {
    static std::once_flag flag;
    static bool ok = false;
    std::call_once(flag, [] { ok = (sodium_init() >= 0); });
    return ok;
}

std::expected<KeyPair, QString> generateKeyPair() {
    if (!ensureInitialized()) {
        return std::unexpected(u"libsodium initialization failed"_s);
    }

    std::array<unsigned char, kKeyBytes> priv{};
    std::array<unsigned char, kKeyBytes> pub{};

    randombytes_buf(priv.data(), priv.size());
    priv[0] &= 248U;
    priv[31] &= 127U;
    priv[31] |= 64U;

    if (crypto_scalarmult_curve25519_base(pub.data(), priv.data()) != 0) {
        sodium_memzero(priv.data(), priv.size());
        return std::unexpected(u"Curve25519 scalar multiplication failed"_s);
    }

    QByteArray privB64 = QByteArray::fromRawData(reinterpret_cast<const char*>(priv.data()), kKeyBytes).toBase64();
    QByteArray pubB64 = QByteArray::fromRawData(reinterpret_cast<const char*>(pub.data()), kKeyBytes).toBase64();

    KeyPair pair;
    pair.privateKeyB64 = QString::fromLatin1(privB64);
    pair.publicKeyB64 = QString::fromLatin1(pubB64);

    secureWipe(privB64);
    secureWipe(pubB64);
    sodium_memzero(priv.data(), priv.size());
    sodium_memzero(pub.data(), pub.size());
    return pair;
}

std::expected<QString, QString> derivePublicKey(QStringView privateKeyB64) {
    if (!ensureInitialized()) {
        return std::unexpected(u"libsodium initialization failed"_s);
    }

    auto decoded = decodeBase64Key(privateKeyB64);
    if (!decoded) {
        return std::unexpected(decoded.error());
    }

    std::array<unsigned char, kKeyBytes> pub{};
    const auto rc = crypto_scalarmult_curve25519_base(
        pub.data(), reinterpret_cast<const unsigned char*>(decoded->constData()));
    secureWipe(*decoded);

    if (rc != 0) {
        return std::unexpected(u"Failed to derive Curve25519 public key"_s);
    }

    QByteArray pubB64 = QByteArray::fromRawData(reinterpret_cast<const char*>(pub.data()), kKeyBytes).toBase64();
    QString result = QString::fromLatin1(pubB64);
    secureWipe(pubB64);
    sodium_memzero(pub.data(), pub.size());
    return result;
}

std::expected<QString, QString> generateRandomKey32B64() {
    if (!ensureInitialized()) {
        return std::unexpected(u"libsodium initialization failed"_s);
    }
    std::array<unsigned char, kKeyBytes> raw{};
    randombytes_buf(raw.data(), raw.size());
    QByteArray b64Bytes = QByteArray::fromRawData(reinterpret_cast<const char*>(raw.data()), kKeyBytes).toBase64();
    QString b64 = QString::fromLatin1(b64Bytes);
    secureWipe(b64Bytes);
    sodium_memzero(raw.data(), raw.size());
    return b64;
}

std::expected<QByteArray, QString> decodeBase64Key(QStringView keyB64) {
    QString trimmed = keyB64.trimmed().toString();
    if (trimmed.size() != 44 || !trimmed.endsWith(u'=')) {
        secureWipe(trimmed);
        return std::unexpected(u"Key must be 44-character standard Base64"_s);
    }
    QByteArray latin = trimmed.toLatin1();
    secureWipe(trimmed);
    auto decoded = QByteArray::fromBase64Encoding(
        latin, QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
    secureWipe(latin);
    if (decoded.decodingStatus != QByteArray::Base64DecodingStatus::Ok
        || decoded.decoded.size() != kKeyBytes) {
        secureWipe(decoded.decoded);
        return std::unexpected(u"Invalid 32-byte Base64 key encoding"_s);
    }
    return decoded.decoded;
}

bool isValidBase64Key(QStringView keyB64) {
    auto res = decodeBase64Key(keyB64);
    if (res) {
        secureWipe(*res);
        return true;
    }
    return false;
}

std::expected<QString, QString> keyBase64ToHex(QStringView keyB64) {
    auto raw = decodeBase64Key(keyB64);
    if (!raw) {
        return std::unexpected(raw.error());
    }
    QByteArray hexBytes = raw->toHex();
    QString hex = QString::fromLatin1(hexBytes);
    secureWipe(hexBytes);
    secureWipe(*raw);
    return hex;
}

std::expected<QString, QString> keyHexToBase64(QStringView keyHex) {
    QString trimmed = keyHex.trimmed().toString();
    if (trimmed.size() != 64) {
        secureWipe(trimmed);
        return std::unexpected(u"Hex key must be exactly 64 characters"_s);
    }
    for (const QChar ch : trimmed) {
        const auto u = ch.unicode();
        const bool isHex = (u >= '0' && u <= '9') || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F');
        if (!isHex) {
            secureWipe(trimmed);
            return std::unexpected(u"Invalid hexadecimal character in key"_s);
        }
    }
    QByteArray latin = trimmed.toLatin1();
    secureWipe(trimmed);
    QByteArray raw = QByteArray::fromHex(latin);
    secureWipe(latin);
    if (raw.size() != kKeyBytes) {
        secureWipe(raw);
        return std::unexpected(u"Decoded hex key is not 32 bytes"_s);
    }
    QByteArray b64Bytes = raw.toBase64();
    QString b64 = QString::fromLatin1(b64Bytes);
    secureWipe(b64Bytes);
    secureWipe(raw);
    return b64;
}

QString keyFingerprint(QStringView keyB64) {
    if (!ensureInitialized()) {
        return u"—"_s;
    }
    auto raw = decodeBase64Key(keyB64);
    if (!raw) {
        return u"—"_s;
    }
    std::array<unsigned char, crypto_generichash_BYTES_MIN> hash{};
    if (crypto_generichash(hash.data(), hash.size(),
                           reinterpret_cast<const unsigned char*>(raw->constData()),
                           static_cast<unsigned long long>(raw->size()), nullptr, 0) != 0) {
        secureWipe(*raw);
        return u"—"_s;
    }
    secureWipe(*raw);

    QString out;
    out.reserve(23);
    for (size_t i = 0; i < 8; ++i) {
        if (i > 0) {
            out += u':';
        }
        out += QString::number(hash[i], 16).rightJustified(2, u'0').toUpper();
    }
    return out;
}

uint32_t randomUniform(uint32_t upperBound) {
    ensureInitialized();
    if (upperBound <= 1) {
        return 0;
    }
    return randombytes_uniform(upperBound);
}

uint32_t randomRange(uint32_t minVal, uint32_t maxVal) {
    if (minVal >= maxVal) {
        return minVal;
    }
    const uint64_t span = static_cast<uint64_t>(maxVal) - static_cast<uint64_t>(minVal) + 1ULL;
    if (span > 0xFFFFFFFFULL) {
        ensureInitialized();
        return randombytes_random();
    }
    return minVal + randomUniform(static_cast<uint32_t>(span));
}

void secureWipe(QByteArray& data) {
    if (!data.isEmpty()) {
        sodium_memzero(data.data(), static_cast<size_t>(data.size()));
    }
    data.clear();
}

void secureWipe(QString& str) {
    if (!str.isEmpty()) {
        sodium_memzero(str.data(), static_cast<size_t>(str.size()) * sizeof(QChar));
    }
    str.clear();
}

} // namespace lethe::crypto
