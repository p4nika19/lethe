#pragma once

#include <QByteArray>
#include <QString>
#include <QStringView>

#include <cstdint>
#include <expected>

namespace lethe::crypto {

struct KeyPair {
    QString privateKeyB64;
    QString publicKeyB64;
};

bool ensureInitialized();

std::expected<KeyPair, QString> generateKeyPair();
std::expected<QString, QString> derivePublicKey(QStringView privateKeyB64);
std::expected<QString, QString> generateRandomKey32B64();

bool isValidBase64Key(QStringView keyB64);
std::expected<QByteArray, QString> decodeBase64Key(QStringView keyB64);
std::expected<QString, QString> keyBase64ToHex(QStringView keyB64);
std::expected<QString, QString> keyHexToBase64(QStringView keyHex);
QString keyFingerprint(QStringView keyB64);

uint32_t randomUniform(uint32_t upperBound);
uint32_t randomRange(uint32_t minVal, uint32_t maxVal);

void secureWipe(QByteArray& data);
void secureWipe(QString& str);

} // namespace lethe::crypto
