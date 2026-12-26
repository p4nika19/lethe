#pragma once

#include "common/protocol/awg_config.h"

#include <QImage>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <expected>

namespace lethe::core {

class QrCodec {
public:
    static std::expected<QImage, QString> encode(
        QStringView payload,
        int moduleScale = 8,
        int quietZoneModules = 4);

    static std::expected<QString, QString> encodePngDataUrl(
        QStringView payload,
        int moduleScale = 8,
        int quietZoneModules = 4);

    static std::expected<QStringList, QString> encodeMultiPartDataUrls(
        const protocol::TunnelConfig& cfg,
        int modulePx = 8,
        int quietModules = 4,
        int maxChunkBytes = 850);

    static std::expected<QString, QString> decode(const QImage& image);
    static std::expected<QString, QString> decodeFile(const QString& filePath);
};

} // namespace lethe::core
