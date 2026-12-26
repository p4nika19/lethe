#include "common/protocol/awg_config.h"

#include "common/crypto/keys.h"
#include "common/network/cidr.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <array>

namespace lethe::protocol {

using namespace Qt::StringLiterals;

namespace {

constexpr int kWgInitSize = 148;
constexpr int kWgResponseSize = 92;
constexpr int kWgCookieSize = 64;
constexpr int kWgTransportOverhead = 32;

bool hasControlChars(QStringView sv) {
    for (const QChar c : sv) {
        const ushort u = c.unicode();
        if (u < 0x20U || u == 0x7FU) {
            return true;
        }
    }
    return false;
}

bool isAwg31BoolEnabled(QStringView val) {
    const QString s = val.trimmed().toString().toLower();
    return !s.isEmpty() && s != u"off"_s && s != u"0"_s && s != u"false"_s;
}

std::optional<uint32_t> parseOptionalUInt(QStringView value, bool* okOut = nullptr) {
    const QString trimmed = value.trimmed().toString();
    if (trimmed.isEmpty()) {
        if (okOut) {
            *okOut = true;
        }
        return std::nullopt;
    }
    bool ok = false;
    const uint64_t parsed = trimmed.toULongLong(&ok);
    if (!ok || parsed > 0xFFFFFFFFULL) {
        if (okOut) {
            *okOut = false;
        }
        return std::nullopt;
    }
    if (okOut) {
        *okOut = true;
    }
    return static_cast<uint32_t>(parsed);
}

QString normalizeBoolField(QStringView val) {
    const QString lower = val.trimmed().toString().toLower();
    if (lower.isEmpty()) {
        return {};
    }
    if (lower == u"on"_s || lower == u"1"_s || lower == u"true"_s || lower == u"t"_s || lower == u"yes"_s) {
        return u"on"_s;
    }
    return u"off"_s;
}

QStringList splitCsv(QStringView raw) {
    QStringList out;
    for (const auto& part : raw.toString().split(u',')) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) {
            out.append(trimmed);
        }
    }
    return out;
}

QString stripInlineComment(const QString& line) {
    bool inAngle = false;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar c = line[i];
        if (c == u'<') {
            inAngle = true;
        } else if (c == u'>') {
            inAngle = false;
        } else if (!inAngle && (c == u'#' || c == u';')) {
            return line.left(i);
        }
    }
    return line;
}

} // namespace

QString versionToDisplay(ProtocolVersion ver) {
    switch (ver) {
    case ProtocolVersion::WireGuard:
        return u"WireGuard"_s;
    case ProtocolVersion::Awg10:
        return u"AmneziaWG 1.0"_s;
    case ProtocolVersion::Awg15:
        return u"AmneziaWG 1.5"_s;
    case ProtocolVersion::Awg20:
        return u"AmneziaWG 2.0"_s;
    case ProtocolVersion::Awg31:
        return u"AmneziaWG 3.1"_s;
    }
    return u"WireGuard"_s;
}

QString versionToTag(ProtocolVersion ver) {
    switch (ver) {
    case ProtocolVersion::WireGuard:
        return u"WG"_s;
    case ProtocolVersion::Awg10:
        return u"AWG 1.0"_s;
    case ProtocolVersion::Awg15:
        return u"AWG 1.5"_s;
    case ProtocolVersion::Awg20:
        return u"AWG 2.0"_s;
    case ProtocolVersion::Awg31:
        return u"AWG 3.1"_s;
    }
    return u"WG"_s;
}

bool parseBoolFlag(QStringView value) {
    const QString lower = value.trimmed().toString().toLower();
    return lower == u"on"_s || lower == u"1"_s || lower == u"true"_s || lower == u"t"_s || lower == u"yes"_s;
}

std::expected<RangeValue, QString> RangeValue::parse(QStringView text) {
    if (hasControlChars(text)) {
        return std::unexpected(u"Range value contains invalid control characters"_s);
    }
    const QString trimmed = text.trimmed().toString();
    if (trimmed.isEmpty()) {
        return std::unexpected(u"Empty numeric or range value"_s);
    }

    const qsizetype dash = trimmed.indexOf(u'-');
    if (dash < 0) {
        bool ok = false;
        const qulonglong val = trimmed.toULongLong(&ok);
        if (!ok || val > 0xFFFFFFFFULL) {
            return std::unexpected(u"Invalid uint32 value '%1'"_s.arg(trimmed));
        }
        return RangeValue{static_cast<uint32_t>(val), static_cast<uint32_t>(val), false};
    }

    if (trimmed.indexOf(u'-', dash + 1) >= 0) {
        return std::unexpected(u"Malformed range '%1' (multiple hyphens)"_s.arg(trimmed));
    }

    const QString leftStr = trimmed.left(dash).trimmed();
    const QString rightStr = trimmed.mid(dash + 1).trimmed();
    bool okL = false;
    bool okR = false;
    const qulonglong minV = leftStr.toULongLong(&okL);
    const qulonglong maxV = rightStr.toULongLong(&okR);
    if (!okL || !okR || minV > 0xFFFFFFFFULL || maxV > 0xFFFFFFFFULL) {
        return std::unexpected(u"Invalid uint32 range bounds in '%1'"_s.arg(trimmed));
    }
    if (minV > maxV) {
        return std::unexpected(u"Range lower bound (%1) exceeds upper bound (%2)"_s.arg(minV).arg(maxV));
    }
    return RangeValue{static_cast<uint32_t>(minV), static_cast<uint32_t>(maxV), minV != maxV};
}

bool RangeValue::overlapsWith(const RangeValue& other) const {
    return min <= other.max && other.min <= max;
}

QString RangeValue::toString() const {
    if (!isRange && min == max) {
        return QString::number(min);
    }
    return u"%1-%2"_s.arg(min).arg(max);
}

CpsInspection inspectCpsSignature(QStringView expression) {
    CpsInspection res;
    if (hasControlChars(expression)) {
        res.valid = false;
        res.error = u"CPS signature contains invalid control characters"_s;
        return res;
    }
    const QString trimmed = expression.trimmed().toString();
    if (trimmed.isEmpty()) {
        return res;
    }

    qsizetype pos = 0;
    while (pos < trimmed.size()) {
        while (pos < trimmed.size() && trimmed[pos].isSpace()) {
            ++pos;
        }
        if (pos >= trimmed.size()) {
            break;
        }
        if (trimmed[pos] != u'<') {
            res.valid = false;
            res.error = u"Expected '<' tag start at offset %1"_s.arg(pos);
            return res;
        }
        const qsizetype close = trimmed.indexOf(u'>', pos + 1);
        if (close < 0) {
            res.valid = false;
            res.error = u"Unclosed CPS tag starting at offset %1"_s.arg(pos);
            return res;
        }

        const QString body = trimmed.mid(pos + 1, close - pos - 1).trimmed();
        const QStringList parts = body.split(QRegularExpression(u"\\s+"_s), Qt::SkipEmptyParts);
        if (parts.isEmpty()) {
            res.valid = false;
            res.error = u"Empty CPS tag '<>' at offset %1"_s.arg(pos);
            return res;
        }

        const QString tag = parts[0].toLower();
        if (tag == u"c"_s || tag == u"t"_s) {
            if (parts.size() != 1) {
                res.valid = false;
                res.error = u"Tag <%1> takes no arguments"_s.arg(tag);
                return res;
            }
            res.estimatedBytes += 4;
        } else if (tag == u"r"_s || tag == u"rc"_s || tag == u"rd"_s) {
            if (parts.size() != 2) {
                res.valid = false;
                res.error = u"Tag <%1> requires byte length argument"_s.arg(tag);
                return res;
            }
            bool ok = false;
            const int len = parts[1].toInt(&ok);
            if (!ok || len <= 0 || len > 1024) {
                res.valid = false;
                res.error = u"Tag <%1> length must be in 1..1024 (got '%2')"_s.arg(tag, parts[1]);
                return res;
            }
            res.estimatedBytes += len;
        } else if (tag == u"b"_s) {
            if (parts.size() != 2) {
                res.valid = false;
                res.error = u"Tag <b> requires a 0x-prefixed hex payload"_s;
                return res;
            }
            QString hex = parts[1];
            if (hex.startsWith(u"0x"_s, Qt::CaseInsensitive)) {
                hex = hex.mid(2);
            } else {
                res.valid = false;
                res.error = u"Tag <b> payload must start with '0x'"_s;
                return res;
            }
            if (hex.isEmpty() || (hex.size() % 2) != 0) {
                res.valid = false;
                res.error = u"Tag <b> hex payload must have an even non-zero number of hex digits"_s;
                return res;
            }
            for (const QChar c : hex) {
                const auto u = c.unicode();
                const bool isHex = (u >= '0' && u <= '9') || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F');
                if (!isHex) {
                    res.valid = false;
                    res.error = u"Invalid hex digit '%1' inside <b> tag"_s.arg(c);
                    return res;
                }
            }
            res.estimatedBytes += static_cast<int>(hex.size() / 2);
        } else {
            res.valid = false;
            res.error = u"Unknown CPS tag '<%1>' (supported: b, c, t, r, rc, rd)"_s.arg(tag);
            return res;
        }

        ++res.tokenCount;
        pos = close + 1;
    }

    if (res.estimatedBytes > 1472) {
        res.valid = false;
        res.error = u"CPS packet size (%1 B) exceeds safe UDP payload limit (1472 B)"_s.arg(res.estimatedBytes);
    }
    return res;
}

bool ObfuscationParams::hasAnyAwgParams() const {
    return jc.has_value() || jmin.has_value() || jmax.has_value()
        || s1.has_value() || s2.has_value() || s3.has_value() || s4.has_value()
        || !h1.trimmed().isEmpty() || !h2.trimmed().isEmpty()
        || !h3.trimmed().isEmpty() || !h4.trimmed().isEmpty()
        || !i1.trimmed().isEmpty() || !i2.trimmed().isEmpty() || !i3.trimmed().isEmpty()
        || !i4.trimmed().isEmpty() || !i5.trimmed().isEmpty()
        || !headerProtectionKey.trimmed().isEmpty()
        || !contentPaddingAddition.trimmed().isEmpty()
        || !rekeyAfterTime.trimmed().isEmpty()
        || !rekeyTimeout.trimmed().isEmpty()
        || !rejectAfterTime.trimmed().isEmpty()
        || !keepaliveTimeout.trimmed().isEmpty()
        || !maxHandshakeAttempts.trimmed().isEmpty()
        || isAwg31BoolEnabled(randomTrailers)
        || isAwg31BoolEnabled(disableCookies);
}

ProtocolVersion ObfuscationParams::detectVersion() const {
    if (!headerProtectionKey.trimmed().isEmpty()
        || !contentPaddingAddition.trimmed().isEmpty()
        || !rekeyAfterTime.trimmed().isEmpty()
        || !rekeyTimeout.trimmed().isEmpty()
        || !rejectAfterTime.trimmed().isEmpty()
        || !keepaliveTimeout.trimmed().isEmpty()
        || !maxHandshakeAttempts.trimmed().isEmpty()
        || isAwg31BoolEnabled(randomTrailers)
        || isAwg31BoolEnabled(disableCookies)) {
        return ProtocolVersion::Awg31;
    }

    if (s3.has_value() || s4.has_value()
        || h1.contains(u'-') || h2.contains(u'-') || h3.contains(u'-') || h4.contains(u'-')) {
        return ProtocolVersion::Awg20;
    }

    if (!i1.trimmed().isEmpty() || !i2.trimmed().isEmpty() || !i3.trimmed().isEmpty()
        || !i4.trimmed().isEmpty() || !i5.trimmed().isEmpty()) {
        return ProtocolVersion::Awg15;
    }

    if (hasAnyAwgParams()) {
        return ProtocolVersion::Awg10;
    }

    return ProtocolVersion::WireGuard;
}

QJsonObject ObfuscationParams::toJson() const {
    QJsonObject obj;
    auto putOpt = [&](const QString& key, const std::optional<uint32_t>& v) {
        if (v.has_value()) {
            obj.insert(key, QString::number(*v));
        }
    };
    auto putStr = [&](const QString& key, const QString& v) {
        if (!v.trimmed().isEmpty()) {
            obj.insert(key, v.trimmed());
        }
    };

    putOpt(u"Jc"_s, jc);
    putOpt(u"Jmin"_s, jmin);
    putOpt(u"Jmax"_s, jmax);
    putOpt(u"S1"_s, s1);
    putOpt(u"S2"_s, s2);
    putOpt(u"S3"_s, s3);
    putOpt(u"S4"_s, s4);
    putStr(u"H1"_s, h1);
    putStr(u"H2"_s, h2);
    putStr(u"H3"_s, h3);
    putStr(u"H4"_s, h4);
    putStr(u"I1"_s, i1);
    putStr(u"I2"_s, i2);
    putStr(u"I3"_s, i3);
    putStr(u"I4"_s, i4);
    putStr(u"I5"_s, i5);
    putStr(u"HeaderProtectionKey"_s, headerProtectionKey);
    putStr(u"ContentPaddingAddition"_s, contentPaddingAddition);
    putStr(u"RekeyAfterTime"_s, rekeyAfterTime);
    putStr(u"RekeyTimeout"_s, rekeyTimeout);
    putStr(u"RejectAfterTime"_s, rejectAfterTime);
    putStr(u"KeepaliveTimeout"_s, keepaliveTimeout);
    putStr(u"MaxHandshakeAttempts"_s, maxHandshakeAttempts);
    putStr(u"RandomTrailers"_s, randomTrailers);
    putStr(u"DisableCookies"_s, disableCookies);
    return obj;
}

ObfuscationParams ObfuscationParams::fromJson(const QJsonObject& obj) {
    ObfuscationParams p;
    auto readUInt = [&](const QString& key) -> std::optional<uint32_t> {
        const auto val = obj.value(key);
        if (val.isUndefined() || val.isNull()) {
            return std::nullopt;
        }
        if (val.isDouble()) {
            const auto d = val.toDouble();
            if (d >= 0.0) {
                return static_cast<uint32_t>(d);
            }
            return std::nullopt;
        }
        return parseOptionalUInt(val.toString());
    };
    auto readStr = [&](const QString& key) -> QString {
        const auto val = obj.value(key);
        if (val.isDouble()) {
            return QString::number(static_cast<qint64>(val.toDouble()));
        }
        return val.toString().trimmed();
    };

    p.jc = readUInt(u"Jc"_s);
    p.jmin = readUInt(u"Jmin"_s);
    p.jmax = readUInt(u"Jmax"_s);
    p.s1 = readUInt(u"S1"_s);
    p.s2 = readUInt(u"S2"_s);
    p.s3 = readUInt(u"S3"_s);
    p.s4 = readUInt(u"S4"_s);
    p.h1 = readStr(u"H1"_s);
    p.h2 = readStr(u"H2"_s);
    p.h3 = readStr(u"H3"_s);
    p.h4 = readStr(u"H4"_s);
    p.i1 = readStr(u"I1"_s);
    p.i2 = readStr(u"I2"_s);
    p.i3 = readStr(u"I3"_s);
    p.i4 = readStr(u"I4"_s);
    p.i5 = readStr(u"I5"_s);
    p.headerProtectionKey = readStr(u"HeaderProtectionKey"_s);
    p.contentPaddingAddition = readStr(u"ContentPaddingAddition"_s);
    p.rekeyAfterTime = readStr(u"RekeyAfterTime"_s);
    p.rekeyTimeout = readStr(u"RekeyTimeout"_s);
    p.rejectAfterTime = readStr(u"RejectAfterTime"_s);
    p.keepaliveTimeout = readStr(u"KeepaliveTimeout"_s);
    p.maxHandshakeAttempts = readStr(u"MaxHandshakeAttempts"_s);
    p.randomTrailers = normalizeBoolField(readStr(u"RandomTrailers"_s));
    p.disableCookies = normalizeBoolField(readStr(u"DisableCookies"_s));
    return p;
}

QString PeerSection::endpointString() const {
    if (endpointHost.isEmpty()) {
        return {};
    }
    if (endpointHost.contains(u':') && !endpointHost.startsWith(u'[')) {
        return u"[%1]:%2"_s.arg(endpointHost).arg(endpointPort);
    }
    return u"%1:%2"_s.arg(endpointHost).arg(endpointPort);
}

bool PeerSection::hasCustomAllowedIps() const {
    if (allowedIps.isEmpty()) {
        return false;
    }
    QSet<QString> normalized;
    for (const auto& entry : allowedIps) {
        normalized.insert(entry.trimmed());
    }
    const QSet<QString> fullV4V6 = {u"0.0.0.0/0"_s, u"::/0"_s};
    const QSet<QString> fullV4 = {u"0.0.0.0/0"_s};
    return normalized != fullV4V6 && normalized != fullV4;
}

QStringList ValidationReport::errorMessages() const {
    QStringList out;
    for (const auto& issue : issues) {
        if (issue.isError) {
            out.append(u"%1: %2"_s.arg(issue.field, issue.message));
        }
    }
    return out;
}

QStringList ValidationReport::warningMessages() const {
    QStringList out;
    for (const auto& issue : issues) {
        if (!issue.isError) {
            out.append(u"%1: %2"_s.arg(issue.field, issue.message));
        }
    }
    return out;
}

ProtocolVersion TunnelConfig::detectVersion() const {
    auto v = iface.obfuscation.detectVersion();
    if (v != ProtocolVersion::Awg31 && peer.persistentKeepalive.contains(u'-')) {
        return ProtocolVersion::Awg31;
    }
    return v;
}

PacketAnatomy TunnelConfig::computePacketAnatomy() const {
    PacketAnatomy a;
    const int s1 = static_cast<int>(iface.obfuscation.s1.value_or(0));
    const int s2 = static_cast<int>(iface.obfuscation.s2.value_or(0));
    const int s3 = static_cast<int>(iface.obfuscation.s3.value_or(0));
    const int s4 = static_cast<int>(iface.obfuscation.s4.value_or(0));

    a.initBytes = kWgInitSize + s1;
    a.responseBytes = kWgResponseSize + s2;
    a.cookieBytes = kWgCookieSize + s3;
    a.transportOverheadBytes = kWgTransportOverhead + s4;

    if (!iface.obfuscation.contentPaddingAddition.trimmed().isEmpty()) {
        if (auto r = RangeValue::parse(iface.obfuscation.contentPaddingAddition)) {
            a.maxPaddingBytes = static_cast<int>(r->max);
        }
    }

    const std::array<int, 4> sizes = {a.initBytes, a.responseBytes, a.cookieBytes, a.transportOverheadBytes};
    for (size_t i = 0; i < sizes.size(); ++i) {
        for (size_t j = i + 1; j < sizes.size(); ++j) {
            if (sizes[i] == sizes[j]) {
                a.hasSizeCollision = true;
            }
        }
    }

    // Ethernet 1500 - IPv6(40) - UDP(8) - WG(32) - S4 - ContentPaddingAddition(max)
    const int rawMtu = 1500 - 40 - 8 - a.transportOverheadBytes - a.maxPaddingBytes;
    a.recommendedMtu = std::clamp(rawMtu, 1280, 1420);
    return a;
}

ValidationReport TunnelConfig::validate() const {
    ValidationReport report;
    report.detectedVersion = detectVersion();
    report.anatomy = computePacketAnatomy();

    auto addErr = [&](const QString& field, const QString& msg) {
        report.valid = false;
        report.issues.append({true, field, msg});
    };
    auto addWarn = [&](const QString& field, const QString& msg) {
        report.issues.append({false, field, msg});
    };

    if (!crypto::isValidBase64Key(iface.privateKey)) {
        addErr(u"PrivateKey"_s, u"Must be a valid 32-byte Base64 Curve25519 key"_s);
    }

    if (iface.addresses.isEmpty()) {
        addErr(u"Address"_s, u"At least one interface IP address/CIDR is required"_s);
    } else {
        for (const auto& addr : iface.addresses) {
            if (auto parsed = net::parsePrefix(addr); !parsed) {
                addErr(u"Address"_s, parsed.error());
            }
        }
    }

    for (const auto& dns : iface.dnsServers) {
        QHostAddress ip;
        if (!ip.setAddress(dns.trimmed())) {
            addErr(u"DNS"_s, u"Invalid DNS IP address '%1'"_s.arg(dns));
        }
    }

    if (iface.mtu < 576 || iface.mtu > 65535) {
        addErr(u"MTU"_s, u"MTU must be between 576 and 65535"_s);
    } else if (iface.mtu > report.anatomy.recommendedMtu + 44) {
        addWarn(u"MTU"_s, u"MTU %1 may cause UDP fragmentation with current AWG overhead (recommended <= %2)"_s
                              .arg(iface.mtu)
                              .arg(report.anatomy.recommendedMtu));
    }

    if (!crypto::isValidBase64Key(peer.publicKey)) {
        addErr(u"PublicKey"_s, u"Must be a valid 32-byte Base64 Curve25519 public key"_s);
    }

    if (!peer.presharedKey.trimmed().isEmpty() && !crypto::isValidBase64Key(peer.presharedKey)) {
        addErr(u"PresharedKey"_s, u"PresharedKey must be a valid 32-byte Base64 key"_s);
    }

    if (peer.endpointHost.trimmed().isEmpty()) {
        addErr(u"Endpoint"_s, u"Peer endpoint host is required"_s);
    } else if (hasControlChars(peer.endpointHost) || peer.endpointHost.trimmed().startsWith(u'-')
               || peer.endpointHost.contains(u' ')) {
        addErr(u"Endpoint"_s, u"Peer endpoint host contains invalid characters"_s);
    }
    if (peer.endpointPort == 0) {
        addErr(u"Endpoint"_s, u"Peer endpoint port must be in 1..65535"_s);
    }

    for (const auto& allowed : peer.allowedIps) {
        if (auto parsed = net::parsePrefix(allowed); !parsed) {
            addErr(u"AllowedIPs"_s, parsed.error());
        }
    }

    if (!peer.persistentKeepalive.trimmed().isEmpty()) {
        if (auto ka = RangeValue::parse(peer.persistentKeepalive); !ka) {
            addErr(u"PersistentKeepalive"_s, ka.error());
        } else if (ka->max > 65535) {
            addErr(u"PersistentKeepalive"_s, u"Keepalive interval cannot exceed 65535 seconds"_s);
        }
    }

    const auto& obf = iface.obfuscation;
    if (obf.jmin.has_value() && obf.jmax.has_value() && *obf.jmin > *obf.jmax) {
        addErr(u"Jmin/Jmax"_s, u"Jmin (%1) must be less than or equal to Jmax (%2)"_s.arg(*obf.jmin).arg(*obf.jmax));
    }
    if (obf.jc.has_value() && *obf.jc > 128) {
        addWarn(u"Jc"_s, u"High junk packet count (%1) may increase handshake latency"_s.arg(*obf.jc));
    }
    if (obf.jmax.has_value() && *obf.jmax > 1280) {
        addWarn(u"Jmax"_s, u"Junk packet max size (%1) exceeds minimum IPv6 MTU (1280)"_s.arg(*obf.jmax));
    }
    if (obf.s1.value_or(0) > 1132 || obf.s2.value_or(0) > 1188 || obf.s3.value_or(0) > 1216 || obf.s4.value_or(0) > 64) {
        addWarn(u"S1-S4"_s, u"Large S-padding values may cause fragmentation on standard networks"_s);
    }

    if (report.anatomy.hasSizeCollision) {
        addErr(u"S1-S4"_s,
               u"Packet sizes must all be pairwise distinct: Init=%1, Resp=%2, Cookie=%3, Data=%4"_s
                   .arg(report.anatomy.initBytes)
                   .arg(report.anatomy.responseBytes)
                   .arg(report.anatomy.cookieBytes)
                   .arg(report.anatomy.transportOverheadBytes));
    }

    // Validate H1..H4 ranges & disjointness
    struct HeaderEntry {
        QString name;
        RangeValue range;
    };
    QList<HeaderEntry> parsedHeaders;
    const std::array<std::pair<QString, QString>, 4> headers = {{
        {u"H1"_s, obf.h1},
        {u"H2"_s, obf.h2},
        {u"H3"_s, obf.h3},
        {u"H4"_s, obf.h4},
    }};
    for (const auto& [name, val] : headers) {
        if (val.trimmed().isEmpty()) {
            continue;
        }
        auto parsed = RangeValue::parse(val);
        if (!parsed) {
            addErr(name, parsed.error());
        } else {
            parsedHeaders.append({name, *parsed});
        }
    }
    for (qsizetype i = 0; i < parsedHeaders.size(); ++i) {
        for (qsizetype j = i + 1; j < parsedHeaders.size(); ++j) {
            if (parsedHeaders[i].range.overlapsWith(parsedHeaders[j].range)) {
                addErr(u"%1/%2"_s.arg(parsedHeaders[i].name, parsedHeaders[j].name),
                       u"Magic header values/ranges overlap (%1 vs %2)"_s
                           .arg(parsedHeaders[i].range.toString(), parsedHeaders[j].range.toString()));
            }
        }
    }

    // Validate CPS I1..I5
    const std::array<std::pair<QString, QString>, 5> cpsList = {{
        {u"I1"_s, obf.i1},
        {u"I2"_s, obf.i2},
        {u"I3"_s, obf.i3},
        {u"I4"_s, obf.i4},
        {u"I5"_s, obf.i5},
    }};
    for (const auto& [name, expr] : cpsList) {
        if (expr.trimmed().isEmpty()) {
            continue;
        }
        const auto insp = inspectCpsSignature(expr);
        if (!insp.valid) {
            addErr(name, insp.error);
        }
    }

    // Validate AWG 3.1 parameters
    if (!obf.headerProtectionKey.trimmed().isEmpty()
        && !crypto::isValidBase64Key(obf.headerProtectionKey)) {
        addErr(u"HeaderProtectionKey"_s, u"Must be a valid 32-byte Base64 key"_s);
    }

    const std::array<std::pair<QString, QString>, 6> awg31Ranges = {{
        {u"ContentPaddingAddition"_s, obf.contentPaddingAddition},
        {u"RekeyAfterTime"_s, obf.rekeyAfterTime},
        {u"RekeyTimeout"_s, obf.rekeyTimeout},
        {u"RejectAfterTime"_s, obf.rejectAfterTime},
        {u"KeepaliveTimeout"_s, obf.keepaliveTimeout},
        {u"MaxHandshakeAttempts"_s, obf.maxHandshakeAttempts},
    }};
    for (const auto& [name, val] : awg31Ranges) {
        if (val.trimmed().isEmpty()) {
            continue;
        }
        if (auto r = RangeValue::parse(val); !r) {
            addErr(name, r.error());
        }
    }

    return report;
}

QJsonObject TunnelConfig::toJson() const {
    QJsonObject obj;
    obj.insert(u"name"_s, name);

    QJsonObject ifObj;
    ifObj.insert(u"privateKey"_s, iface.privateKey);
    ifObj.insert(u"addresses"_s, QJsonArray::fromStringList(iface.addresses));
    ifObj.insert(u"dnsServers"_s, QJsonArray::fromStringList(iface.dnsServers));
    ifObj.insert(u"mtu"_s, iface.mtu);
    if (iface.listenPort.has_value()) {
        ifObj.insert(u"listenPort"_s, static_cast<int>(*iface.listenPort));
    }
    if (!iface.table.isEmpty()) {
        ifObj.insert(u"table"_s, iface.table);
    }
    ifObj.insert(u"obfuscation"_s, iface.obfuscation.toJson());
    obj.insert(u"interface"_s, ifObj);

    QJsonObject peerObj;
    peerObj.insert(u"publicKey"_s, peer.publicKey);
    if (!peer.presharedKey.isEmpty()) {
        peerObj.insert(u"presharedKey"_s, peer.presharedKey);
    }
    peerObj.insert(u"endpointHost"_s, peer.endpointHost);
    peerObj.insert(u"endpointPort"_s, static_cast<int>(peer.endpointPort));
    peerObj.insert(u"allowedIps"_s, QJsonArray::fromStringList(peer.allowedIps));
    peerObj.insert(u"persistentKeepalive"_s, peer.persistentKeepalive);
    obj.insert(u"peer"_s, peerObj);

    return obj;
}

TunnelConfig TunnelConfig::fromJson(const QJsonObject& obj) {
    TunnelConfig cfg;
    cfg.name = obj.value(u"name"_s).toString();

    const auto ifObj = obj.value(u"interface"_s).toObject();
    cfg.iface.privateKey = ifObj.value(u"privateKey"_s).toString();
    for (const auto& v : ifObj.value(u"addresses"_s).toArray()) {
        cfg.iface.addresses.append(v.toString());
    }
    for (const auto& v : ifObj.value(u"dnsServers"_s).toArray()) {
        cfg.iface.dnsServers.append(v.toString());
    }
    cfg.iface.mtu = ifObj.value(u"mtu"_s).toInt(1376);
    if (ifObj.contains(u"listenPort"_s)) {
        cfg.iface.listenPort = static_cast<uint16_t>(ifObj.value(u"listenPort"_s).toInt());
    }
    cfg.iface.table = ifObj.value(u"table"_s).toString();
    cfg.iface.obfuscation = ObfuscationParams::fromJson(ifObj.value(u"obfuscation"_s).toObject());

    const auto peerObj = obj.value(u"peer"_s).toObject();
    cfg.peer.publicKey = peerObj.value(u"publicKey"_s).toString();
    cfg.peer.presharedKey = peerObj.value(u"presharedKey"_s).toString();
    cfg.peer.endpointHost = peerObj.value(u"endpointHost"_s).toString();
    cfg.peer.endpointPort = static_cast<uint16_t>(peerObj.value(u"endpointPort"_s).toInt(55424));
    cfg.peer.allowedIps.clear();
    for (const auto& v : peerObj.value(u"allowedIps"_s).toArray()) {
        cfg.peer.allowedIps.append(v.toString());
    }
    if (cfg.peer.allowedIps.isEmpty()) {
        cfg.peer.allowedIps = {u"0.0.0.0/0"_s, u"::/0"_s};
    }
    cfg.peer.persistentKeepalive = peerObj.value(u"persistentKeepalive"_s).toString();
    return cfg;
}

std::expected<TunnelConfig, QString> parseWgConf(QStringView text, QStringView fallbackName) {
    TunnelConfig cfg;
    cfg.name = fallbackName.toString();
    cfg.peer.allowedIps.clear();
    cfg.peer.persistentKeepalive.clear();

    enum class Section : uint8_t { None, Interface, Peer };
    Section section = Section::None;
    bool sawInterface = false;
    bool sawPeer = false;

    const QStringList lines = text.toString().split(u'\n');
    int lineNo = 0;

    for (const QString& rawLine : lines) {
        ++lineNo;
        const QString line = stripInlineComment(rawLine).trimmed();
        if (line.isEmpty()) {
            continue;
        }

        if (line.startsWith(u'[') && line.endsWith(u']')) {
            const QString header = line.mid(1, line.size() - 2).trimmed().toLower();
            if (header == u"interface"_s) {
                section = Section::Interface;
                sawInterface = true;
            } else if (header == u"peer"_s) {
                if (sawPeer) {
                    return std::unexpected(
                        u"Line %1: multiple [Peer] sections are not supported in a single profile"_s.arg(lineNo));
                }
                section = Section::Peer;
                sawPeer = true;
            } else {
                return std::unexpected(u"Line %1: unknown section '[%2]'"_s.arg(lineNo).arg(header));
            }
            continue;
        }

        const qsizetype eq = line.indexOf(u'=');
        if (eq <= 0) {
            return std::unexpected(u"Line %1: expected 'Key = Value'"_s.arg(lineNo));
        }

        const QString key = line.left(eq).trimmed().toLower();
        const QString val = line.mid(eq + 1).trimmed();

        if (section == Section::Interface) {
            bool ok = true;
            if (key == u"privatekey"_s) {
                cfg.iface.privateKey = val;
            } else if (key == u"address"_s) {
                cfg.iface.addresses.append(splitCsv(val));
            } else if (key == u"dns"_s) {
                cfg.iface.dnsServers.append(splitCsv(val));
            } else if (key == u"mtu"_s) {
                const auto parsed = parseOptionalUInt(val, &ok);
                if (!ok || !parsed) {
                    return std::unexpected(u"Line %1: invalid MTU '%2'"_s.arg(lineNo).arg(val));
                }
                cfg.iface.mtu = static_cast<int>(*parsed);
            } else if (key == u"listenport"_s) {
                const auto parsed = parseOptionalUInt(val, &ok);
                if (!ok || !parsed || *parsed > 65535) {
                    return std::unexpected(u"Line %1: invalid ListenPort '%2'"_s.arg(lineNo).arg(val));
                }
                cfg.iface.listenPort = static_cast<uint16_t>(*parsed);
            } else if (key == u"table"_s) {
                cfg.iface.table = val;
            } else if (key == u"jc"_s) {
                cfg.iface.obfuscation.jc = parseOptionalUInt(val, &ok);
            } else if (key == u"jmin"_s) {
                cfg.iface.obfuscation.jmin = parseOptionalUInt(val, &ok);
            } else if (key == u"jmax"_s) {
                cfg.iface.obfuscation.jmax = parseOptionalUInt(val, &ok);
            } else if (key == u"s1"_s) {
                cfg.iface.obfuscation.s1 = parseOptionalUInt(val, &ok);
            } else if (key == u"s2"_s) {
                cfg.iface.obfuscation.s2 = parseOptionalUInt(val, &ok);
            } else if (key == u"s3"_s) {
                cfg.iface.obfuscation.s3 = parseOptionalUInt(val, &ok);
            } else if (key == u"s4"_s) {
                cfg.iface.obfuscation.s4 = parseOptionalUInt(val, &ok);
            } else if (key == u"h1"_s) {
                cfg.iface.obfuscation.h1 = val;
            } else if (key == u"h2"_s) {
                cfg.iface.obfuscation.h2 = val;
            } else if (key == u"h3"_s) {
                cfg.iface.obfuscation.h3 = val;
            } else if (key == u"h4"_s) {
                cfg.iface.obfuscation.h4 = val;
            } else if (key == u"i1"_s) {
                cfg.iface.obfuscation.i1 = val;
            } else if (key == u"i2"_s) {
                cfg.iface.obfuscation.i2 = val;
            } else if (key == u"i3"_s) {
                cfg.iface.obfuscation.i3 = val;
            } else if (key == u"i4"_s) {
                cfg.iface.obfuscation.i4 = val;
            } else if (key == u"i5"_s) {
                cfg.iface.obfuscation.i5 = val;
            } else if (key == u"headerprotectionkey"_s) {
                cfg.iface.obfuscation.headerProtectionKey = val;
            } else if (key == u"contentpaddingaddition"_s) {
                cfg.iface.obfuscation.contentPaddingAddition = val;
            } else if (key == u"rekeyaftertime"_s) {
                cfg.iface.obfuscation.rekeyAfterTime = val;
            } else if (key == u"rekeytimeout"_s) {
                cfg.iface.obfuscation.rekeyTimeout = val;
            } else if (key == u"rejectaftertime"_s) {
                cfg.iface.obfuscation.rejectAfterTime = val;
            } else if (key == u"keepalivetimeout"_s) {
                cfg.iface.obfuscation.keepaliveTimeout = val;
            } else if (key == u"maxhandshakeattempts"_s) {
                cfg.iface.obfuscation.maxHandshakeAttempts = val;
            } else if (key == u"randomtrailers"_s) {
                cfg.iface.obfuscation.randomTrailers = normalizeBoolField(val);
            } else if (key == u"disablecookies"_s) {
                cfg.iface.obfuscation.disableCookies = normalizeBoolField(val);
            }

            if (!ok) {
                return std::unexpected(u"Line %1: invalid numeric value '%2' for '%3'"_s.arg(lineNo).arg(val, key));
            }
        } else if (section == Section::Peer) {
            if (key == u"publickey"_s) {
                cfg.peer.publicKey = val;
            } else if (key == u"presharedkey"_s) {
                cfg.peer.presharedKey = val;
            } else if (key == u"endpoint"_s) {
                auto ep = net::parseEndpoint(val);
                if (!ep) {
                    return std::unexpected(u"Line %1: %2"_s.arg(lineNo).arg(ep.error()));
                }
                cfg.peer.endpointHost = ep->host;
                cfg.peer.endpointPort = ep->port;
            } else if (key == u"allowedips"_s) {
                cfg.peer.allowedIps.append(splitCsv(val));
            } else if (key == u"persistentkeepalive"_s) {
                cfg.peer.persistentKeepalive = val;
            }
        } else {
            return std::unexpected(u"Line %1: key outside [Interface] or [Peer] section"_s.arg(lineNo));
        }
    }

    if (!sawInterface || !sawPeer) {
        return std::unexpected(u"Configuration must contain both [Interface] and [Peer] sections"_s);
    }

    if (cfg.peer.allowedIps.isEmpty()) {
        cfg.peer.allowedIps = {u"0.0.0.0/0"_s, u"::/0"_s};
    }

    if (cfg.name.trimmed().isEmpty()) {
        cfg.name = cfg.peer.endpointHost.isEmpty() ? u"Imported Tunnel"_s : cfg.peer.endpointHost;
    }

    return cfg;
}

QString serializeWgConf(const TunnelConfig& cfg) {
    QString out;
    out.reserve(1024);

    out += u"[Interface]\n"_s;
    out += u"PrivateKey = %1\n"_s.arg(cfg.iface.privateKey.trimmed());
    if (!cfg.iface.addresses.isEmpty()) {
        out += u"Address = %1\n"_s.arg(cfg.iface.addresses.join(u", "_s));
    }
    if (!cfg.iface.dnsServers.isEmpty()) {
        out += u"DNS = %1\n"_s.arg(cfg.iface.dnsServers.join(u", "_s));
    }
    if (cfg.iface.mtu > 0) {
        out += u"MTU = %1\n"_s.arg(cfg.iface.mtu);
    }
    if (cfg.iface.listenPort.has_value()) {
        out += u"ListenPort = %1\n"_s.arg(*cfg.iface.listenPort);
    }
    if (!cfg.iface.table.trimmed().isEmpty()) {
        out += u"Table = %1\n"_s.arg(cfg.iface.table.trimmed());
    }

    const auto& o = cfg.iface.obfuscation;
    auto writeOpt = [&](QStringView key, const std::optional<uint32_t>& v) {
        if (v.has_value()) {
            out += u"%1 = %2\n"_s.arg(key).arg(*v);
        }
    };
    auto writeStr = [&](QStringView key, const QString& v) {
        if (!v.trimmed().isEmpty()) {
            out += u"%1 = %2\n"_s.arg(key, v.trimmed());
        }
    };

    writeOpt(u"Jc", o.jc);
    writeOpt(u"Jmin", o.jmin);
    writeOpt(u"Jmax", o.jmax);
    writeOpt(u"S1", o.s1);
    writeOpt(u"S2", o.s2);
    writeOpt(u"S3", o.s3);
    writeOpt(u"S4", o.s4);
    writeStr(u"H1", o.h1);
    writeStr(u"H2", o.h2);
    writeStr(u"H3", o.h3);
    writeStr(u"H4", o.h4);
    writeStr(u"I1", o.i1);
    writeStr(u"I2", o.i2);
    writeStr(u"I3", o.i3);
    writeStr(u"I4", o.i4);
    writeStr(u"I5", o.i5);
    writeStr(u"HeaderProtectionKey", o.headerProtectionKey);
    writeStr(u"ContentPaddingAddition", o.contentPaddingAddition);
    writeStr(u"RekeyAfterTime", o.rekeyAfterTime);
    writeStr(u"RekeyTimeout", o.rekeyTimeout);
    writeStr(u"RejectAfterTime", o.rejectAfterTime);
    writeStr(u"KeepaliveTimeout", o.keepaliveTimeout);
    writeStr(u"MaxHandshakeAttempts", o.maxHandshakeAttempts);
    writeStr(u"RandomTrailers", o.randomTrailers);
    writeStr(u"DisableCookies", o.disableCookies);

    out += u"\n[Peer]\n"_s;
    out += u"PublicKey = %1\n"_s.arg(cfg.peer.publicKey.trimmed());
    if (!cfg.peer.presharedKey.trimmed().isEmpty()) {
        out += u"PresharedKey = %1\n"_s.arg(cfg.peer.presharedKey.trimmed());
    }
    if (!cfg.peer.endpointHost.trimmed().isEmpty()) {
        out += u"Endpoint = %1\n"_s.arg(cfg.peer.endpointString());
    }
    if (!cfg.peer.allowedIps.isEmpty()) {
        out += u"AllowedIPs = %1\n"_s.arg(cfg.peer.allowedIps.join(u", "_s));
    }
    if (!cfg.peer.persistentKeepalive.trimmed().isEmpty()) {
        out += u"PersistentKeepalive = %1\n"_s.arg(cfg.peer.persistentKeepalive.trimmed());
    }
    return out;
}

std::expected<QByteArray, QString> serializeUapiInterface(
    const TunnelConfig& cfg,
    bool replacePeers,
    uint32_t fwmark) {
    auto privHex = crypto::keyBase64ToHex(cfg.iface.privateKey);
    if (!privHex) {
        return std::unexpected(u"Invalid PrivateKey: %1"_s.arg(privHex.error()));
    }

    QByteArray out;
    out.reserve(512);
    out += "set=1\n";
    out += "private_key=" + privHex->toLatin1() + "\n";
    if (cfg.iface.listenPort.has_value()) {
        out += "listen_port=" + QByteArray::number(*cfg.iface.listenPort) + "\n";
    }
    if (fwmark > 0) {
        out += "fwmark=" + QByteArray::number(fwmark) + "\n";
    }
    if (replacePeers) {
        out += "replace_peers=true\n";
    }

    const auto& o = cfg.iface.obfuscation;
    auto writeOpt = [&](const char* key, const std::optional<uint32_t>& v) {
        if (v.has_value()) {
            out += key;
            out += '=';
            out += QByteArray::number(*v);
            out += '\n';
        }
    };
    auto writeRange = [&](const char* key, const QString& v) -> std::expected<void, QString> {
        const QString t = v.trimmed();
        if (t.isEmpty()) {
            return {};
        }
        auto parsed = RangeValue::parse(v);
        if (!parsed) {
            return std::unexpected(u"Invalid UAPI field '%1': %2"_s.arg(QString::fromLatin1(key), parsed.error()));
        }
        out += key;
        out += '=';
        out += parsed->toString().toLatin1();
        out += '\n';
        return {};
    };
    auto writeCps = [&](const char* key, const QString& v) -> std::expected<void, QString> {
        if (hasControlChars(v)) {
            return std::unexpected(u"Invalid control characters in UAPI field '%1'"_s.arg(QString::fromLatin1(key)));
        }
        const QString t = v.trimmed();
        if (t.isEmpty()) {
            return {};
        }
        const auto insp = inspectCpsSignature(t);
        if (!insp.valid) {
            return std::unexpected(u"Invalid CPS field '%1': %2"_s.arg(QString::fromLatin1(key), insp.error));
        }
        out += key;
        out += '=';
        out += t.toUtf8();
        out += '\n';
        return {};
    };

    writeOpt("jc", o.jc);
    writeOpt("jmin", o.jmin);
    writeOpt("jmax", o.jmax);
    writeOpt("s1", o.s1);
    writeOpt("s2", o.s2);
    writeOpt("s3", o.s3);
    writeOpt("s4", o.s4);

    for (const auto& [k, v] : std::array<std::pair<const char*, const QString&>, 4>{{
             {"h1", o.h1}, {"h2", o.h2}, {"h3", o.h3}, {"h4", o.h4},
         }}) {
        if (auto r = writeRange(k, v); !r) {
            crypto::secureWipe(out);
            return std::unexpected(r.error());
        }
    }
    for (const auto& [k, v] : std::array<std::pair<const char*, const QString&>, 5>{{
             {"i1", o.i1}, {"i2", o.i2}, {"i3", o.i3}, {"i4", o.i4}, {"i5", o.i5},
         }}) {
        if (auto r = writeCps(k, v); !r) {
            crypto::secureWipe(out);
            return std::unexpected(r.error());
        }
    }

    if (!o.headerProtectionKey.trimmed().isEmpty()) {
        auto hpkHex = crypto::keyBase64ToHex(o.headerProtectionKey);
        if (!hpkHex) {
            crypto::secureWipe(out);
            return std::unexpected(u"Invalid HeaderProtectionKey: %1"_s.arg(hpkHex.error()));
        }
        out += "header_protection_key=" + hpkHex->toLatin1() + "\n";
        crypto::secureWipe(*hpkHex);
    }

    for (const auto& [k, v] : std::array<std::pair<const char*, const QString&>, 6>{{
             {"content_padding_addition", o.contentPaddingAddition},
             {"rekey_after_time", o.rekeyAfterTime},
             {"rekey_timeout", o.rekeyTimeout},
             {"reject_after_time", o.rejectAfterTime},
             {"keepalive_timeout", o.keepaliveTimeout},
             {"max_handshake_attempts", o.maxHandshakeAttempts},
         }}) {
        if (auto r = writeRange(k, v); !r) {
            crypto::secureWipe(out);
            return std::unexpected(r.error());
        }
    }

    if (!o.randomTrailers.trimmed().isEmpty()) {
        out += "random_trailers=";
        out += parseBoolFlag(o.randomTrailers) ? "1\n" : "0\n";
    }
    if (!o.disableCookies.trimmed().isEmpty()) {
        out += "disable_cookies=";
        out += parseBoolFlag(o.disableCookies) ? "1\n" : "0\n";
    }

    crypto::secureWipe(*privHex);
    out += '\n';
    return out;
}

std::expected<QByteArray, QString> serializeUapiPeer(
    const TunnelConfig& cfg,
    QStringView resolvedEndpointIp,
    const QStringList& overrideAllowedIps) {
    auto pubHex = crypto::keyBase64ToHex(cfg.peer.publicKey);
    if (!pubHex) {
        return std::unexpected(u"Invalid peer PublicKey: %1"_s.arg(pubHex.error()));
    }

    QByteArray out;
    out.reserve(512);
    out += "set=1\n";
    out += "public_key=" + pubHex->toLatin1() + "\n";

    if (!cfg.peer.presharedKey.trimmed().isEmpty()) {
        auto pskHex = crypto::keyBase64ToHex(cfg.peer.presharedKey);
        if (!pskHex) {
            crypto::secureWipe(out);
            return std::unexpected(u"Invalid PresharedKey: %1"_s.arg(pskHex.error()));
        }
        out += "preshared_key=" + pskHex->toLatin1() + "\n";
        crypto::secureWipe(*pskHex);
    }

    const QString epHost = resolvedEndpointIp.trimmed().isEmpty()
        ? cfg.peer.endpointHost.trimmed()
        : resolvedEndpointIp.trimmed().toString();
    if (hasControlChars(epHost) || epHost.contains(u' ')) {
        crypto::secureWipe(out);
        return std::unexpected(u"Endpoint host contains invalid characters"_s);
    }
    if (!epHost.isEmpty() && cfg.peer.endpointPort > 0) {
        if (epHost.contains(u':') && !epHost.startsWith(u'[')) {
            out += "endpoint=[" + epHost.toLatin1() + "]:" + QByteArray::number(cfg.peer.endpointPort) + "\n";
        } else {
            out += "endpoint=" + epHost.toLatin1() + ":" + QByteArray::number(cfg.peer.endpointPort) + "\n";
        }
    }

    out += "replace_allowed_ips=true\n";

    const QStringList& ips = overrideAllowedIps.isEmpty() ? cfg.peer.allowedIps : overrideAllowedIps;
    for (const QString& cidr : ips) {
        auto parsed = net::parsePrefix(cidr);
        if (!parsed) {
            crypto::secureWipe(out);
            return std::unexpected(u"Invalid AllowedIP '%1': %2"_s.arg(cidr, parsed.error()));
        }
        out += "allowed_ip=" + parsed->toString().toLatin1() + "\n";
    }

    if (!cfg.peer.persistentKeepalive.trimmed().isEmpty()) {
        auto ka = RangeValue::parse(cfg.peer.persistentKeepalive);
        if (!ka || ka->max > 65535) {
            crypto::secureWipe(out);
            return std::unexpected(u"Invalid PersistentKeepalive for UAPI"_s);
        }
        out += "persistent_keepalive_interval=" + ka->toString().toLatin1() + "\n";
    }

    out += '\n';
    return out;
}

std::expected<QByteArray, QString> serializeUapiRemovePeer(QStringView publicKeyB64) {
    auto pubHex = crypto::keyBase64ToHex(publicKeyB64);
    if (!pubHex) {
        return std::unexpected(pubHex.error());
    }
    QByteArray out = "set=1\npublic_key=" + pubHex->toLatin1() + "\nremove=true\n\n";
    return out;
}

std::expected<UapiDeviceStatus, QString> parseUapiStatus(QByteArrayView rawResponse) {
    UapiDeviceStatus status;
    UapiPeerStatus* currentPeer = nullptr;
    qint64 pendingHandshakeSec = 0;
    qint64 pendingHandshakeNsec = 0;
    bool hasHandshake = false;
    bool sawErrno = false;

    auto flushHandshake = [&] {
        if (currentPeer && hasHandshake) {
            currentPeer->lastHandshakeMs = pendingHandshakeSec * 1000LL + pendingHandshakeNsec / 1000000LL;
        }
        pendingHandshakeSec = 0;
        pendingHandshakeNsec = 0;
        hasHandshake = false;
    };

    qsizetype pos = 0;
    const qsizetype total = rawResponse.size();
    while (pos < total) {
        qsizetype nl = rawResponse.indexOf('\n', pos);
        if (nl < 0) {
            nl = total;
        }
        QByteArrayView line = rawResponse.sliced(pos, nl - pos).trimmed();
        pos = nl + 1;
        if (line.isEmpty()) {
            continue;
        }
        const qsizetype eq = line.indexOf('=');
        if (eq <= 0) {
            continue;
        }
        const QByteArrayView key = line.sliced(0, eq);
        const QByteArrayView val = line.sliced(eq + 1);

        if (key == "errno") {
            bool ok = false;
            const int code = val.toInt(&ok);
            if (!ok) {
                return std::unexpected(u"Malformed errno in UAPI response"_s);
            }
            status.errCode = code;
            sawErrno = true;
        } else if (key == "listen_port") {
            status.listenPort = static_cast<uint16_t>(val.toUInt());
        } else if (key == "fwmark") {
            status.fwmark = val.toUInt();
        } else if (key == "public_key") {
            flushHandshake();
            UapiPeerStatus peer;
            auto b64 = crypto::keyHexToBase64(QString::fromLatin1(val));
            if (!b64) {
                return std::unexpected(u"Malformed peer public_key in UAPI response"_s);
            }
            peer.publicKeyB64 = *b64;
            status.peers.append(peer);
            currentPeer = &status.peers.last();
        } else if (currentPeer) {
            if (key == "endpoint") {
                currentPeer->endpoint = QString::fromLatin1(val);
            } else if (key == "rx_bytes") {
                currentPeer->rxBytes = val.toULongLong();
            } else if (key == "tx_bytes") {
                currentPeer->txBytes = val.toULongLong();
            } else if (key == "last_handshake_time_sec") {
                pendingHandshakeSec = val.toLongLong();
                hasHandshake = true;
            } else if (key == "last_handshake_time_nsec") {
                pendingHandshakeNsec = val.toLongLong();
                hasHandshake = true;
            } else if (key == "allowed_ip") {
                currentPeer->allowedIps.append(QString::fromLatin1(val));
            }
        }
    }

    flushHandshake();
    if (!sawErrno) {
        return std::unexpected(u"Incomplete UAPI response (missing errno)"_s);
    }
    return status;
}

} // namespace lethe::protocol
