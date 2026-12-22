#pragma once

#include "common/protocol/awg_config.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <cstdint>
#include <expected>

namespace lethe::protocol {

struct QrChunk {
    uint8_t totalChunks = 1;
    uint8_t chunkIndex = 0;
    QByteArray payload;
};

std::expected<QString, QString> encodeVpnUri(const TunnelConfig& cfg);
std::expected<TunnelConfig, QString> decodeVpnUri(QStringView uri);

bool isVpnUri(QStringView text);

// Amnezia multi-part QR chunk framing (magic 1984 = 0x07C0)
std::expected<QStringList, QString> encodeMultiPartQrPayloads(const TunnelConfig& cfg, int maxChunkBytes = 850);
std::expected<QrChunk, QString> decodeQrChunk(QStringView encodedChunk);
std::expected<TunnelConfig, QString> reassembleMultiPartQr(const QList<QrChunk>& chunks);

} // namespace lethe::protocol
