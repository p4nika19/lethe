#pragma once

#include "common/protocol/awg_config.h"

#include <QImage>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <expected>

namespace lethe::core {

enum class ImportFormat {
    WgConf,
    VpnUri,
    QrImage,
    Unknown,
};

struct ImportResult {
    ImportFormat format = ImportFormat::Unknown;
    protocol::TunnelConfig config;
};

class ConfigImporter {
public:
    static std::expected<ImportResult, QString> importFromText(
        QStringView text,
        QStringView fallbackName = {});

    static std::expected<ImportResult, QString> importFromFile(const QString& filePath);
    static std::expected<ImportResult, QString> importFromQrImage(const QImage& image);
    static std::expected<ImportResult, QString> importFromMultiPartQrChunks(
        const QStringList& rawChunks);

    static std::expected<void, QString> exportToConfFile(
        const protocol::TunnelConfig& cfg,
        const QString& filePath);

    static std::expected<void, QString> exportToQrPngFile(
        const protocol::TunnelConfig& cfg,
        bool asVpnUri,
        const QString& filePath);
};

} // namespace lethe::core
