#include "client/core/import_export/qr_codec.h"

#include "common/protocol/vpn_uri.h"

#include <QBuffer>
#include <QByteArray>
#include <QPainter>

#include <qrencode.h>
#include <ZXing/ReadBarcode.h>

#include <algorithm>
#include <memory>

namespace lethe::core {

using namespace Qt::StringLiterals;

std::expected<QImage, QString> QrCodec::encode(
    QStringView payload,
    int moduleScale,
    int quietZoneModules) {
    const QByteArray utf8 = payload.toString().toUtf8();
    if (utf8.isEmpty()) {
        return std::unexpected(u"Cannot encode empty QR payload"_s);
    }

    const int scale = std::clamp(moduleScale, 2, 32);
    const int margin = std::clamp(quietZoneModules, 1, 16);

    auto deleter = [](QRcode* q) {
        if (q) {
            QRcode_free(q);
        }
    };
    std::unique_ptr<QRcode, decltype(deleter)> qr(
        QRcode_encodeData(static_cast<int>(utf8.size()),
                          reinterpret_cast<const unsigned char*>(utf8.constData()),
                          0, QR_ECLEVEL_M),
        deleter);
    if (!qr) {
        qr.reset(QRcode_encodeData(static_cast<int>(utf8.size()),
                                   reinterpret_cast<const unsigned char*>(utf8.constData()),
                                   0, QR_ECLEVEL_L));
    }

    if (!qr) {
        return std::unexpected(u"libqrencode failed (payload may exceed QR capacity: %1 bytes)"_s.arg(utf8.size()));
    }

    const int totalModules = qr->width + 2 * margin;
    const int imgSize = totalModules * scale;
    QImage img(imgSize, imgSize, QImage::Format_RGB32);
    img.fill(Qt::white);

    const QRgb black = qRgb(16, 17, 20);
    for (int y = 0; y < qr->width; ++y) {
        for (int x = 0; x < qr->width; ++x) {
            if ((qr->data[y * qr->width + x] & 1U) == 0U) {
                continue;
            }
            const int px0 = (x + margin) * scale;
            const int py0 = (y + margin) * scale;
            for (int dy = 0; dy < scale; ++dy) {
                auto* scan = reinterpret_cast<QRgb*>(img.scanLine(py0 + dy));
                for (int dx = 0; dx < scale; ++dx) {
                    scan[px0 + dx] = black;
                }
            }
        }
    }

    return img;
}

std::expected<QString, QString> QrCodec::encodePngDataUrl(
    QStringView payload,
    int moduleScale,
    int quietZoneModules) {
    auto img = encode(payload, moduleScale, quietZoneModules);
    if (!img) {
        return std::unexpected(img.error());
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    if (!img->save(&buffer, "PNG")) {
        return std::unexpected(u"Failed to serialize QR image as PNG"_s);
    }
    return u"data:image/png;base64,"_s + QString::fromLatin1(png.toBase64());
}

std::expected<QStringList, QString> QrCodec::encodeMultiPartDataUrls(
    const protocol::TunnelConfig& cfg,
    int modulePx,
    int quietModules,
    int maxChunkBytes) {
    auto payloads = protocol::encodeMultiPartQrPayloads(cfg, maxChunkBytes);
    if (!payloads) {
        return std::unexpected(payloads.error());
    }

    QStringList urls;
    urls.reserve(payloads->size());
    for (const QString& payload : *payloads) {
        auto url = encodePngDataUrl(payload, modulePx, quietModules);
        if (!url) {
            return std::unexpected(url.error());
        }
        urls.append(std::move(*url));
    }
    return urls;
}

std::expected<QString, QString> QrCodec::decode(const QImage& image) {
    if (image.isNull()) {
        return std::unexpected(u"Empty or invalid image provided for QR decoding"_s);
    }

    QImage prepared = image;
    if (prepared.hasAlphaChannel()) {
        QImage flattened(prepared.size(), QImage::Format_RGB32);
        flattened.fill(Qt::white);
        QPainter painter(&flattened);
        painter.drawImage(0, 0, prepared);
        painter.end();
        prepared = std::move(flattened);
    }

    const QImage gray = prepared.convertToFormat(QImage::Format_Grayscale8);
    const ZXing::ImageView view(
        gray.constBits(),
        gray.width(),
        gray.height(),
        ZXing::ImageFormat::Lum,
        static_cast<int>(gray.bytesPerLine()));

    ZXing::ReaderOptions opts;
    opts.setFormats(ZXing::BarcodeFormat::QRCode);
    opts.setTryHarder(true);
    opts.setTryRotate(true);
    opts.setTryInvert(true);

    const ZXing::Barcode result = ZXing::ReadBarcode(view, opts);
    if (!result.isValid()) {
        return std::unexpected(u"No readable QR code found in image"_s);
    }

    const std::string text = result.text();
    if (text.empty()) {
        return std::unexpected(u"QR code decoded to empty text"_s);
    }
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

std::expected<QString, QString> QrCodec::decodeFile(const QString& filePath) {
    QImage img;
    if (!img.load(filePath)) {
        return std::unexpected(u"Failed to load image file '%1'"_s.arg(filePath));
    }
    return decode(img);
}

} // namespace lethe::core
