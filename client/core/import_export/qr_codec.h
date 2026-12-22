#pragma once

#include <QImage>
#include <QString>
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

    static std::expected<QString, QString> decode(const QImage& image);
    static std::expected<QString, QString> decodeFile(const QString& filePath);
};

} // namespace lethe::core
