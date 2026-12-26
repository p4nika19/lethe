#include "client/core/import_export/config_importer.h"

#include "client/core/import_export/qr_codec.h"
#include "common/crypto/keys.h"
#include "common/protocol/vpn_uri.h"

#include <QBuffer>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QImageReader>
#include <QSaveFile>

namespace lethe::core {

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 kMaxTextFileBytes = 1LL * 1024 * 1024;   // 1 MiB
constexpr qint64 kMaxImageFileBytes = 16LL * 1024 * 1024; // 16 MiB

QString stripAllWhitespace(QStringView text) {
    QString compact;
    compact.reserve(text.size());
    for (const QChar ch : text) {
        if (!ch.isSpace()) {
            compact.append(ch);
        }
    }
    return compact;
}

void applyFallbackNameIfGeneric(protocol::TunnelConfig& cfg, QStringView fallbackName) {
    const QString fb = fallbackName.trimmed().toString();
    if (fb.isEmpty()) {
        return;
    }
    const QString cur = cfg.name.trimmed();
    if (cur.isEmpty() || cur == u"AmneziaWG Tunnel"_s || cur == u"Imported Tunnel"_s) {
        cfg.name = fb;
    }
}

} // namespace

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
            const QString compact = stripAllWhitespace(trimmed);
            if (compact.size() != trimmed.size()) {
                parsed = protocol::decodeVpnUri(compact);
            }
        }
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        applyFallbackNameIfGeneric(*parsed, fallbackName);
        return ImportResult{ImportFormat::VpnUri, std::move(*parsed)};
    }

    if (trimmed.contains(u"[Interface]"_s, Qt::CaseInsensitive)
        && trimmed.contains(u"[Peer]"_s, Qt::CaseInsensitive)) {
        auto parsed = protocol::parseWgConf(trimmed, fallbackName);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        return ImportResult{ImportFormat::WgConf, std::move(*parsed)};
    }

    const QString compact = stripAllWhitespace(trimmed);
    if (compact.size() >= 11) {
        if (auto chunk = protocol::decodeQrChunk(compact)) {
            return std::unexpected(
                u"Multi-part QR chunk %1/%2 detected — scan all parts"_s
                    .arg(chunk->chunkIndex + 1)
                    .arg(chunk->totalChunks));
        }
    }

    // Also try decoding bare Base64URL vpn:// payload without prefix
    if (compact.size() > 32) {
        if (auto parsed = protocol::decodeVpnUri(compact)) {
            applyFallbackNameIfGeneric(*parsed, fallbackName);
            return ImportResult{ImportFormat::VpnUri, std::move(*parsed)};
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

std::expected<ImportResult, QString> ConfigImporter::importFromMultiPartQrChunks(
    const QStringList& rawChunks) {
    if (rawChunks.isEmpty()) {
        return std::unexpected(u"No QR chunks provided"_s);
    }

    if (rawChunks.size() == 1) {
        const QString single = rawChunks.first().trimmed();
        if (protocol::isVpnUri(single)
            || (single.contains(u"[Interface]"_s, Qt::CaseInsensitive)
                && single.contains(u"[Peer]"_s, Qt::CaseInsensitive))) {
            auto res = importFromText(single, u"QR Tunnel"_s);
            if (!res) {
                return std::unexpected(res.error());
            }
            res->format = ImportFormat::QrImage;
            return res;
        }
    }

    QList<protocol::QrChunk> chunks;
    chunks.reserve(rawChunks.size());
    for (const QString& raw : rawChunks) {
        const QString compact = stripAllWhitespace(raw);
        auto chunk = protocol::decodeQrChunk(compact);
        if (!chunk) {
            return std::unexpected(chunk.error());
        }
        chunks.append(std::move(*chunk));
    }

    auto cfg = protocol::reassembleMultiPartQr(chunks);
    if (!cfg) {
        return std::unexpected(cfg.error());
    }
    return ImportResult{ImportFormat::QrImage, std::move(*cfg)};
}

std::expected<ImportResult, QString> ConfigImporter::importFromFile(const QString& filePath) {
    const QFileInfo fi(filePath);
    if (!fi.exists() || !fi.isFile()) {
        return std::unexpected(u"File not found: %1"_s.arg(filePath));
    }

    if (!QImageReader::imageFormat(filePath).isEmpty()) {
        if (fi.size() > kMaxImageFileBytes) {
            return std::unexpected(u"Image file '%1' exceeds 16 MiB size limit"_s.arg(filePath));
        }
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

    if (fi.size() > kMaxTextFileBytes) {
        return std::unexpected(u"Configuration file '%1' exceeds 1 MiB size limit"_s.arg(filePath));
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
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);

    QByteArray confBytes = protocol::serializeWgConf(cfg).toUtf8();
    const qint64 written = f.write(confBytes);
    const qint64 expected = confBytes.size();
    crypto::secureWipe(confBytes);
    if (written != expected) {
        f.cancelWriting();
        return std::unexpected(u"Failed to write '%1': %2"_s.arg(filePath, f.errorString()));
    }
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
    crypto::secureWipe(payload);
    if (!img) {
        return std::unexpected(img.error());
    }

    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    if (!img->save(&buffer, "PNG")) {
        return std::unexpected(u"Failed to serialize QR image as PNG"_s);
    }

    QSaveFile f(filePath);
    if (!f.open(QIODevice::WriteOnly)) {
        return std::unexpected(u"Cannot write QR image '%1': %2"_s.arg(filePath, f.errorString()));
    }
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (f.write(png) != png.size()) {
        f.cancelWriting();
        return std::unexpected(u"Failed to write QR image '%1': %2"_s.arg(filePath, f.errorString()));
    }
    if (!f.commit()) {
        return std::unexpected(u"Failed to save QR image to '%1'"_s.arg(filePath));
    }
    return {};
}

} // namespace lethe::core
