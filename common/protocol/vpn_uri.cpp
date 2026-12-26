#include "common/protocol/vpn_uri.h"

#include "common/crypto/keys.h"

#include <QDataStream>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

#include <zlib.h>

#include <algorithm>
#include <array>
#include <vector>

namespace lethe::protocol {

using namespace Qt::StringLiterals;

namespace {

constexpr int16_t kQrChunkMagic = 1984;
constexpr qsizetype kMaxDecompressedBytes = 8LL * 1024 * 1024;

std::expected<QByteArray, QString> zlibCompressWithBe32Header(const QByteArray& input, int level = 8) {
    uLongf bound = compressBound(static_cast<uLong>(input.size()));
    QByteArray out;
    out.resize(4 + static_cast<qsizetype>(bound));

    const uint32_t origSize = static_cast<uint32_t>(input.size());
    qToBigEndian(origSize, reinterpret_cast<uchar*>(out.data()));

    uLongf destLen = bound;
    const int rc = compress2(
        reinterpret_cast<Bytef*>(out.data() + 4), &destLen,
        reinterpret_cast<const Bytef*>(input.constData()), static_cast<uLong>(input.size()),
        level);
    if (rc != Z_OK) {
        return std::unexpected(u"zlib compression failed (code %1)"_s.arg(rc));
    }
    out.resize(4 + static_cast<qsizetype>(destLen));
    return out;
}

std::expected<QByteArray, QString> zlibDecompressAfterBe32Header(const QByteArray& raw) {
    if (raw.size() < 6) {
        return std::unexpected(u"Compressed payload too short"_s);
    }

    z_stream strm{};
    strm.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(raw.constData() + 4));
    strm.avail_in = static_cast<uInt>(raw.size() - 4);

    if (inflateInit(&strm) != Z_OK) {
        return std::unexpected(u"Failed to initialize zlib inflate stream"_s);
    }

    QByteArray output;
    std::array<char, 16384> buf{};
    int rc = Z_OK;

    while (rc == Z_OK) {
        strm.next_out = reinterpret_cast<Bytef*>(buf.data());
        strm.avail_out = static_cast<uInt>(buf.size());
        rc = inflate(&strm, Z_NO_FLUSH);
        const qsizetype produced = static_cast<qsizetype>(buf.size()) - static_cast<qsizetype>(strm.avail_out);
        if (produced > 0) {
            if (output.size() + produced > kMaxDecompressedBytes) {
                inflateEnd(&strm);
                return std::unexpected(u"Decompressed vpn:// payload exceeds safety limit"_s);
            }
            output.append(buf.data(), produced);
        }
    }

    inflateEnd(&strm);
    if (rc != Z_STREAM_END) {
        return std::unexpected(u"zlib decompression failed (code %1)"_s.arg(rc));
    }
    return output;
}

std::expected<QByteArray, QString> decodeBase64UrlFlexible(QStringView encoded) {
    QByteArray bytes = encoded.trimmed().toString().toLatin1();
    bytes.replace('+', '-');
    bytes.replace('/', '_');
    const auto res = QByteArray::fromBase64Encoding(
        bytes,
        QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals
            | QByteArray::AbortOnBase64DecodingErrors);
    if (res.decodingStatus != QByteArray::Base64DecodingStatus::Ok || res.decoded.isEmpty()) {
        return std::unexpected(u"Failed to Base64URL-decode payload"_s);
    }
    return res.decoded;
}

QString encodeBase64UrlNoPad(const QByteArray& raw) {
    return QString::fromLatin1(raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

void mergeObfuscationFromJson(ObfuscationParams& dst, const QJsonObject& src) {
    const auto parsed = ObfuscationParams::fromJson(src);
    if (parsed.jc.has_value()) dst.jc = parsed.jc;
    if (parsed.jmin.has_value()) dst.jmin = parsed.jmin;
    if (parsed.jmax.has_value()) dst.jmax = parsed.jmax;
    if (parsed.s1.has_value()) dst.s1 = parsed.s1;
    if (parsed.s2.has_value()) dst.s2 = parsed.s2;
    if (parsed.s3.has_value()) dst.s3 = parsed.s3;
    if (parsed.s4.has_value()) dst.s4 = parsed.s4;
    if (!parsed.h1.isEmpty()) dst.h1 = parsed.h1;
    if (!parsed.h2.isEmpty()) dst.h2 = parsed.h2;
    if (!parsed.h3.isEmpty()) dst.h3 = parsed.h3;
    if (!parsed.h4.isEmpty()) dst.h4 = parsed.h4;
    if (!parsed.i1.isEmpty()) dst.i1 = parsed.i1;
    if (!parsed.i2.isEmpty()) dst.i2 = parsed.i2;
    if (!parsed.i3.isEmpty()) dst.i3 = parsed.i3;
    if (!parsed.i4.isEmpty()) dst.i4 = parsed.i4;
    if (!parsed.i5.isEmpty()) dst.i5 = parsed.i5;
    if (!parsed.headerProtectionKey.isEmpty()) dst.headerProtectionKey = parsed.headerProtectionKey;
    if (!parsed.contentPaddingAddition.isEmpty()) dst.contentPaddingAddition = parsed.contentPaddingAddition;
    if (!parsed.rekeyAfterTime.isEmpty()) dst.rekeyAfterTime = parsed.rekeyAfterTime;
    if (!parsed.rekeyTimeout.isEmpty()) dst.rekeyTimeout = parsed.rekeyTimeout;
    if (!parsed.rejectAfterTime.isEmpty()) dst.rejectAfterTime = parsed.rejectAfterTime;
    if (!parsed.keepaliveTimeout.isEmpty()) dst.keepaliveTimeout = parsed.keepaliveTimeout;
    if (!parsed.maxHandshakeAttempts.isEmpty()) dst.maxHandshakeAttempts = parsed.maxHandshakeAttempts;
    if (!parsed.randomTrailers.isEmpty()) dst.randomTrailers = parsed.randomTrailers;
    if (!parsed.disableCookies.isEmpty()) dst.disableCookies = parsed.disableCookies;
}

QByteArray buildAmneziaJsonBytes(const TunnelConfig& cfg) {
    const auto ver = cfg.detectVersion();
    const bool isModern = (ver == ProtocolVersion::Awg20 || ver == ProtocolVersion::Awg31);
    const QString containerName = isModern ? u"amnezia-awg2"_s : u"amnezia-awg"_s;

    QString clientPub;
    if (auto derived = crypto::derivePublicKey(cfg.iface.privateKey)) {
        clientPub = *derived;
    }

    QString clientIp;
    if (!cfg.iface.addresses.isEmpty()) {
        clientIp = cfg.iface.addresses.first().section(u'/', 0, 0).trimmed();
    }

    QJsonObject lastCfg = cfg.iface.obfuscation.toJson();
    lastCfg.insert(u"config"_s, serializeWgConf(cfg));
    lastCfg.insert(u"hostName"_s, cfg.peer.endpointHost);
    lastCfg.insert(u"port"_s, static_cast<int>(cfg.peer.endpointPort));
    lastCfg.insert(u"client_ip"_s, clientIp);
    lastCfg.insert(u"client_priv_key"_s, cfg.iface.privateKey);
    if (!clientPub.isEmpty()) {
        lastCfg.insert(u"client_pub_key"_s, clientPub);
        lastCfg.insert(u"clientId"_s, clientPub);
    }
    lastCfg.insert(u"server_pub_key"_s, cfg.peer.publicKey);
    if (!cfg.peer.presharedKey.isEmpty()) {
        lastCfg.insert(u"psk_key"_s, cfg.peer.presharedKey);
    }
    lastCfg.insert(u"allowed_ips"_s, QJsonArray::fromStringList(cfg.peer.allowedIps));
    lastCfg.insert(u"persistent_keep_alive"_s, cfg.peer.persistentKeepalive);
    lastCfg.insert(u"mtu"_s, QString::number(cfg.iface.mtu));

    QJsonObject awgObj = cfg.iface.obfuscation.toJson();
    awgObj.insert(u"port"_s, QString::number(cfg.peer.endpointPort));
    awgObj.insert(u"transport_proto"_s, u"udp"_s);
    if (ver == ProtocolVersion::Awg31) {
        awgObj.insert(u"protocol_version"_s, u"3.1"_s);
    } else if (ver == ProtocolVersion::Awg20) {
        awgObj.insert(u"protocol_version"_s, u"2"_s);
    } else if (ver == ProtocolVersion::Awg15) {
        awgObj.insert(u"protocol_version"_s, u"1.5"_s);
    }
    awgObj.insert(u"isThirdPartyConfig"_s, true);
    awgObj.insert(u"last_config"_s,
                  QString::fromUtf8(QJsonDocument(lastCfg).toJson(QJsonDocument::Compact)));

    QJsonObject containerObj;
    containerObj.insert(u"container"_s, containerName);
    containerObj.insert(u"awg"_s, awgObj);

    QJsonObject root;
    root.insert(u"format_version"_s, 1);
    root.insert(u"description"_s, cfg.name.isEmpty() ? cfg.peer.endpointHost : cfg.name);
    root.insert(u"hostName"_s, cfg.peer.endpointHost);
    if (!cfg.iface.dnsServers.isEmpty()) {
        root.insert(u"dns1"_s, cfg.iface.dnsServers.value(0));
        if (cfg.iface.dnsServers.size() > 1 && cfg.iface.dnsServers.value(0) != u"172.29.172.254"_s) {
            root.insert(u"dns2"_s, cfg.iface.dnsServers.value(1));
        }
    }
    root.insert(u"defaultContainer"_s, containerName);
    root.insert(u"containers"_s, QJsonArray{containerObj});

    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

std::expected<TunnelConfig, QString> parseAmneziaJson(const QByteArray& jsonBytes) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return std::unexpected(u"Invalid JSON inside vpn:// payload: %1"_s.arg(err.errorString()));
    }

    const QJsonObject root = doc.object();
    const int formatVersion = root.value(u"format_version"_s).toInt(0);
    if (formatVersion > 1) {
        return std::unexpected(u"Unsupported vpn:// format_version: %1"_s.arg(formatVersion));
    }

    const QJsonArray containers = root.value(u"containers"_s).toArray();
    QJsonObject awgObj;
    bool foundAwg = false;
    const QString defaultContainer = root.value(u"defaultContainer"_s).toString();

    for (const auto& item : containers) {
        const QJsonObject cObj = item.toObject();
        const QString cName = cObj.value(u"container"_s).toString();
        if (cObj.contains(u"awg"_s)) {
            if (!foundAwg || cName == defaultContainer) {
                awgObj = cObj.value(u"awg"_s).toObject();
                foundAwg = true;
            }
        } else if (cObj.contains(u"wireguard"_s) && !foundAwg) {
            awgObj = cObj.value(u"wireguard"_s).toObject();
            foundAwg = true;
        }
    }

    if (!foundAwg) {
        return std::unexpected(u"No AmneziaWG or WireGuard container found inside vpn:// link"_s);
    }

    QJsonObject lastCfgObj;
    const QJsonValue lastCfgVal = awgObj.value(u"last_config"_s);
    if (lastCfgVal.isString()) {
        const QByteArray nested = lastCfgVal.toString().toUtf8();
        const QJsonDocument nestedDoc = QJsonDocument::fromJson(nested);
        if (nestedDoc.isObject()) {
            lastCfgObj = nestedDoc.object();
        }
    } else if (lastCfgVal.isObject()) {
        lastCfgObj = lastCfgVal.toObject();
    }

    TunnelConfig cfg;
    const QString description = root.value(u"description"_s).toString().trimmed();

    if (lastCfgObj.contains(u"config"_s) && lastCfgObj.value(u"config"_s).isString()) {
        const QString rawConf = lastCfgObj.value(u"config"_s).toString();
        if (auto parsed = parseWgConf(rawConf, description)) {
            cfg = *parsed;
        }
    }

    if (!description.isEmpty()) {
        cfg.name = description;
    }

    // Apply structured fields from last_config and container awg object
    if (const QString priv = lastCfgObj.value(u"client_priv_key"_s).toString().trimmed(); !priv.isEmpty()) {
        cfg.iface.privateKey = priv;
    }
    if (const QString pub = lastCfgObj.value(u"server_pub_key"_s).toString().trimmed(); !pub.isEmpty()) {
        cfg.peer.publicKey = pub;
    }
    if (const QString psk = lastCfgObj.value(u"psk_key"_s).toString().trimmed(); !psk.isEmpty()) {
        cfg.peer.presharedKey = psk;
    }

    if (cfg.iface.addresses.isEmpty()) {
        if (const QString ip = lastCfgObj.value(u"client_ip"_s).toString().trimmed(); !ip.isEmpty()) {
            cfg.iface.addresses.append(ip.contains(u'/') ? ip : (ip + u"/32"_s));
        }
    }

    // Host/port with cascade override support
    QString host = lastCfgObj.value(u"cascade_endpoint"_s).toString().trimmed();
    if (host.isEmpty()) {
        host = lastCfgObj.value(u"hostName"_s).toString().trimmed();
    }
    if (host.isEmpty()) {
        host = root.value(u"hostName"_s).toString().trimmed();
    }
    if (!host.isEmpty()) {
        cfg.peer.endpointHost = host;
    }

    int port = 0;
    const QString cascadePort = lastCfgObj.value(u"cascade_port"_s).toString().trimmed();
    if (!cascadePort.isEmpty()) {
        port = cascadePort.toInt();
    }
    if (port <= 0) {
        const auto pVal = lastCfgObj.value(u"port"_s);
        port = pVal.isString() ? pVal.toString().toInt() : pVal.toInt();
    }
    if (port <= 0) {
        const auto pVal = awgObj.value(u"port"_s);
        port = pVal.isString() ? pVal.toString().toInt() : pVal.toInt();
    }
    if (port > 0 && port <= 65535) {
        cfg.peer.endpointPort = static_cast<uint16_t>(port);
    }

    if (const auto mtuVal = lastCfgObj.value(u"mtu"_s); !mtuVal.isUndefined() && !mtuVal.isNull()) {
        const int mtu = mtuVal.isString() ? mtuVal.toString().toInt() : mtuVal.toInt();
        if (mtu >= 576 && mtu <= 65535) {
            cfg.iface.mtu = mtu;
        }
    }

    if (const auto kaVal = lastCfgObj.value(u"persistent_keep_alive"_s); !kaVal.isUndefined() && !kaVal.isNull()) {
        const QString ka = kaVal.isString() ? kaVal.toString().trimmed() : QString::number(kaVal.toInt());
        if (!ka.isEmpty()) {
            cfg.peer.persistentKeepalive = ka;
        }
    }

    if (lastCfgObj.contains(u"allowed_ips"_s)) {
        QStringList allowed;
        const auto aVal = lastCfgObj.value(u"allowed_ips"_s);
        if (aVal.isArray()) {
            for (const auto& entry : aVal.toArray()) {
                const QString s = entry.toString().trimmed();
                if (!s.isEmpty()) {
                    allowed.append(s);
                }
            }
        } else if (aVal.isString()) {
            for (const auto& entry : aVal.toString().split(u',')) {
                const QString s = entry.trimmed();
                if (!s.isEmpty()) {
                    allowed.append(s);
                }
            }
        }
        if (!allowed.isEmpty()) {
            cfg.peer.allowedIps = allowed;
        }
    }

    if (cfg.iface.dnsServers.isEmpty()) {
        const QString dns1 = root.value(u"dns1"_s).toString().trimmed();
        const QString dns2 = root.value(u"dns2"_s).toString().trimmed();
        if (!dns1.isEmpty()) {
            cfg.iface.dnsServers.append(dns1);
        }
        if (!dns2.isEmpty() && dns1 != u"172.29.172.254"_s) {
            cfg.iface.dnsServers.append(dns2);
        }
    }

    mergeObfuscationFromJson(cfg.iface.obfuscation, awgObj);
    mergeObfuscationFromJson(cfg.iface.obfuscation, lastCfgObj);

    if (cfg.name.isEmpty()) {
        cfg.name = cfg.peer.endpointHost.isEmpty() ? u"AmneziaWG Tunnel"_s : cfg.peer.endpointHost;
    }

    if (cfg.iface.privateKey.isEmpty() || cfg.peer.publicKey.isEmpty()) {
        return std::unexpected(
            u"vpn:// key is missing client keys (this may be an admin server key without client config)"_s);
    }

    return cfg;
}

} // namespace

bool isVpnUri(QStringView text) {
    return text.trimmed().startsWith(u"vpn://", Qt::CaseInsensitive);
}

std::expected<QString, QString> encodeVpnUri(const TunnelConfig& cfg) {
    QByteArray jsonBytes = buildAmneziaJsonBytes(cfg);
    auto compressed = zlibCompressWithBe32Header(jsonBytes, 8);
    crypto::secureWipe(jsonBytes);
    if (!compressed) {
        return std::unexpected(compressed.error());
    }
    return u"vpn://"_s + encodeBase64UrlNoPad(*compressed);
}

std::expected<TunnelConfig, QString> decodeVpnUri(QStringView uri) {
    QString trimmed = uri.trimmed().toString();
    if (trimmed.startsWith(u"vpn://"_s, Qt::CaseInsensitive)) {
        trimmed = trimmed.mid(6);
    }
    if (trimmed.isEmpty()) {
        return std::unexpected(u"Empty vpn:// payload"_s);
    }

    auto decoded = decodeBase64UrlFlexible(trimmed);
    if (!decoded) {
        return std::unexpected(u"Failed to Base64URL-decode vpn:// string"_s);
    }

    QByteArray jsonBytes;
    if (auto inflated = zlibDecompressAfterBe32Header(*decoded)) {
        jsonBytes = std::move(*inflated);
    } else if (decoded->trimmed().startsWith('{')) {
        jsonBytes = *decoded;
    } else {
        return std::unexpected(u"Could not inflate vpn:// payload: %1"_s.arg(inflated.error()));
    }

    auto parsed = parseAmneziaJson(jsonBytes);
    crypto::secureWipe(jsonBytes);
    return parsed;
}

std::expected<QStringList, QString> encodeMultiPartQrPayloads(const TunnelConfig& cfg, int maxChunkBytes) {
    if (maxChunkBytes < 64) {
        return std::unexpected(u"QR chunk size must be at least 64 bytes"_s);
    }
    QByteArray jsonBytes = buildAmneziaJsonBytes(cfg);
    auto compressed = zlibCompressWithBe32Header(jsonBytes, 8);
    crypto::secureWipe(jsonBytes);
    if (!compressed) {
        return std::unexpected(compressed.error());
    }

    const qsizetype totalLen = compressed->size();
    const int chunksCount = static_cast<int>((totalLen + maxChunkBytes - 1) / maxChunkBytes);
    if (chunksCount <= 0 || chunksCount > 255) {
        return std::unexpected(u"Payload requires too many QR chunks (%1)"_s.arg(chunksCount));
    }

    if (chunksCount == 1) {
        return QStringList{u"vpn://"_s + encodeBase64UrlNoPad(*compressed)};
    }

    QStringList encoded;
    encoded.reserve(chunksCount);
    for (int i = 0; i < chunksCount; ++i) {
        const qsizetype offset = static_cast<qsizetype>(i) * maxChunkBytes;
        const QByteArray slice = compressed->mid(offset, maxChunkBytes);

        QByteArray frame;
        frame.reserve(8 + slice.size());
        QDataStream ds(&frame, QIODevice::WriteOnly);
        ds.setByteOrder(QDataStream::BigEndian);
        ds << kQrChunkMagic;
        ds << static_cast<quint8>(chunksCount);
        ds << static_cast<quint8>(i);
        ds << static_cast<quint32>(slice.size());
        frame.append(slice);

        encoded.append(encodeBase64UrlNoPad(frame));
    }
    return encoded;
}

std::expected<QrChunk, QString> decodeQrChunk(QStringView encodedChunk) {
    auto rawRes = decodeBase64UrlFlexible(encodedChunk);
    if (!rawRes || rawRes->size() < 8) {
        return std::unexpected(u"QR chunk frame is too short"_s);
    }
    const QByteArray& raw = *rawRes;

    QDataStream ds(raw);
    ds.setByteOrder(QDataStream::BigEndian);
    int16_t magic = 0;
    quint8 total = 0;
    quint8 index = 0;
    quint32 len = 0;
    ds >> magic >> total >> index >> len;

    if (magic != kQrChunkMagic) {
        return std::unexpected(u"Invalid multi-part QR magic header"_s);
    }
    if (total == 0 || index >= total) {
        return std::unexpected(u"Invalid QR chunk index %1/%2"_s.arg(index).arg(total));
    }
    if (raw.size() - 8 < static_cast<qsizetype>(len)) {
        return std::unexpected(u"Truncated QR chunk payload"_s);
    }

    return QrChunk{total, index, raw.mid(8, static_cast<qsizetype>(len))};
}

std::expected<TunnelConfig, QString> reassembleMultiPartQr(const QList<QrChunk>& chunks) {
    if (chunks.isEmpty()) {
        return std::unexpected(u"No QR chunks provided"_s);
    }
    const uint8_t total = chunks.first().totalChunks;
    if (total == 0) {
        return std::unexpected(u"Invalid QR chunk count (0)"_s);
    }
    std::vector<QByteArray> ordered(total);
    std::vector<bool> seen(total, false);

    for (const auto& c : chunks) {
        if (c.totalChunks != total || c.chunkIndex >= total) {
            return std::unexpected(u"Inconsistent QR chunk metadata"_s);
        }
        ordered[c.chunkIndex] = c.payload;
        seen[c.chunkIndex] = true;
    }

    for (uint8_t i = 0; i < total; ++i) {
        if (!seen[i]) {
            return std::unexpected(u"Missing QR chunk %1 of %2"_s.arg(i + 1).arg(total));
        }
    }

    QByteArray combined;
    for (const auto& part : ordered) {
        combined.append(part);
    }

    auto inflated = zlibDecompressAfterBe32Header(combined);
    if (!inflated) {
        return std::unexpected(inflated.error());
    }
    auto parsed = parseAmneziaJson(*inflated);
    crypto::secureWipe(*inflated);
    return parsed;
}

} // namespace lethe::protocol
