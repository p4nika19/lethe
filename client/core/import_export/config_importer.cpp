#include "client/core/import_export/config_importer.h"

#include "client/core/import_export/qr_codec.h"
#include "common/protocol/vpn_uri.h"

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace lethe::core {

using namespace Qt::StringLiterals;

std::expected<ImportResult, QString> ConfigImporter::importFromText(
    QStringView text,
    QStringView fallbackName) {
    const QString trimmed = text.trimmed().toString();
    if (trimmed.isEmpty()) {
        return std::unexpected(u"Input text is empty"_s);
    }

    if (protocol::isVpnUri(trimmed)) {
        auto parsed = protocol::decodeVpnUri(trimmed);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        return ImportResult{ImportFormat::VpnUri, *parsed};
    }

    if (trimmed.contains(u"[Interface]"_s, Qt::CaseInsensitive)
        && trimmed.contains(u"[Peer]"_s, Qt::CaseInsensitive)) {
        auto parsed = protocol::parseWgConf(trimmed, fallbackName);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        return ImportResult{ImportFormat::WgConf, *parsed};
    }

    // Also try decoding bare Base64URL vpn:// payload without prefix
    if (!trimmed.contains(u'\n') && trimmed.size() > 32) {
        if (auto parsed = protocol::decodeVpnUri(trimmed)) {
            return ImportResult{ImportFormat::VpnUri, *parsed};
        }
    }

    return std::unexpected(
        u"Unrecognized format: expected AmneziaWG/WireGuard .conf or vpn:// URI"_s);
}

std::expected<ImportResult, QString> ConfigImporter::importFromQrImage(const QImage& image) {
    auto payload = QrCodec::decode(image);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    auto imported = importFromText(*payload, u"QR Tunnel"_s);
    if (!imported) {
        return std::unexpected(imported.error());
    }
    imported->format = ImportFormat::QrImage;
    return imported;
}

std::expected<ImportResult, QString> ConfigImporter::importFromFile(const QString& filePath) {
    const QFileInfo fi(filePath);
    if (!fi.exists() || !fi.isFile()) {
        return std::unexpected(u"File not found: %1"_s.arg(filePath));
    }

    const QString ext = fi.suffix().toLower();
    if (ext == u"png"_s || ext == u"jpg"_s || ext == u"jpeg"_s || ext == u"webp"_s || ext == u"bmp"_s) {
        auto payload = QrCodec::decodeFile(filePath);
        if (!payload) {
            return std::unexpected(payload.error());
        }
        auto imported = importFromText(*payload, fi.completeBaseName());
        if (!imported) {
            return std::unexpected(imported.error());
        }
        imported->format = ImportFormat::QrImage;
        return imported;
    }

    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        return std::unexpected(u"Failed to open '%1': %2"_s.arg(filePath, f.errorString()));
    }
    const QString content = QString::fromUtf8(f.readAll());
    return importFromText(content, fi.completeBaseName());
}

std::expected<void, QString> ConfigImporter::exportToConfFile(
    const protocol::TunnelConfig& cfg,
    const QString& filePath) {
    QSaveFile f(filePath);
    if (!f.open(QIODevice::WriteOnly)) {
        return std::unexpected(u"Cannot write '%1': %2"_s.arg(filePath, f.errorString()));
    }
    f.write(protocol::serializeWgConf(cfg).toUtf8());
    if (!f.commit()) {
        return std::unexpected(u"Failed to commit '%1'"_s.arg(filePath));
    }
    return {};
}

std::expected<void, QString> ConfigImporter::exportToQrPngFile(
    const protocol::TunnelConfig& cfg,
    bool asVpnUri,
    const QString& filePath) {
    QString payload;
    if (asVpnUri) {
        auto uri = protocol::encodeVpnUri(cfg);
        if (!uri) {
            return std::unexpected(uri.error());
        }
        payload = *uri;
    } else {
        payload = protocol::serializeWgConf(cfg);
    }

    auto img = QrCodec::encode(payload, 10, 4);
    if (!img) {
        return std::unexpected(img.error());
    }
    if (!img->save(filePath, "PNG")) {
        return std::unexpected(u"Failed to save QR image to '%1'"_s.arg(filePath));
    }
    return {};
}

} // namespace lethe::core
