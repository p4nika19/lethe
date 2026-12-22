#include "common/protocol/awg_presets.h"

#include "common/crypto/keys.h"

#include <array>

namespace lethe::protocol {

using namespace Qt::StringLiterals;

namespace {

bool hasPacketSizeCollision(uint32_t s1, uint32_t s2, uint32_t s3, uint32_t s4) {
    const std::array<uint32_t, 4> sizes = {148U + s1, 92U + s2, 64U + s3, 32U + s4};
    for (size_t i = 0; i < sizes.size(); ++i) {
        for (size_t j = i + 1; j < sizes.size(); ++j) {
            if (sizes[i] == sizes[j]) {
                return true;
            }
        }
    }
    return false;
}

std::array<RangeValue, 4> generateDisjointHeaderRanges(bool ranges) {
    constexpr uint32_t kMinBase = 10'000'000U;
    constexpr uint32_t kBucketStride = 450'000'000U;
    std::array<RangeValue, 4> out{};

    for (size_t i = 0; i < 4; ++i) {
        const uint32_t lo = kMinBase + static_cast<uint32_t>(i) * kBucketStride;
        const uint32_t hi = lo + kBucketStride - 50'000'000U;
        const uint32_t start = crypto::randomRange(lo, hi - 10'000'000U);
        if (ranges) {
            const uint32_t span = crypto::randomRange(500'000U, 8'000'000U);
            out[i] = RangeValue{start, start + span, true};
        } else {
            out[i] = RangeValue{start, start, false};
        }
    }

    // Fisher-Yates shuffle across H1..H4 so ordering is unpredictable
    for (size_t i = 3; i > 0; --i) {
        const size_t j = crypto::randomUniform(static_cast<uint32_t>(i + 1));
        std::swap(out[i], out[j]);
    }
    return out;
}

} // namespace

QList<ObfuscationPreset> builtinPresets() {
    QList<ObfuscationPreset> list;

    {
        ObfuscationPreset p;
        p.id = u"awg31-stealth"_s;
        p.name = u"AWG 3.1 Balanced Stealth"_s;
        p.summary = u"Header protection key, randomized ranges, trailers, and adaptive padding for modern DPI."_s;
        p.version = ProtocolVersion::Awg31;
        p.recommendedMtu = 1320;
        p.keepalive = u"25-35"_s;
        p.params.jc = 4;
        p.params.jmin = 40;
        p.params.jmax = 70;
        p.params.s1 = 28;
        p.params.s2 = 44;
        p.params.s3 = 20;
        p.params.s4 = 16;
        p.params.h1 = u"104200000-112400000"_s;
        p.params.h2 = u"610500000-619200000"_s;
        p.params.h3 = u"1180000000-1188500000"_s;
        p.params.h4 = u"1740000000-1749000000"_s;
        p.params.contentPaddingAddition = u"10-100"_s;
        p.params.rekeyAfterTime = u"100-120"_s;
        p.params.rekeyTimeout = u"3-7"_s;
        p.params.rejectAfterTime = u"150-180"_s;
        p.params.keepaliveTimeout = u"5-15"_s;
        p.params.maxHandshakeAttempts = u"15-20"_s;
        p.params.randomTrailers = u"on"_s;
        p.params.disableCookies = u"on"_s;
        list.append(p);
    }

    {
        ObfuscationPreset p;
        p.id = u"awg20-ranges"_s;
        p.name = u"AWG 2.0 Range Headers"_s;
        p.summary = u"S1–S4 packet framing plus randomized H1–H4 magic header intervals without v3.1 timers."_s;
        p.version = ProtocolVersion::Awg20;
        p.recommendedMtu = 1376;
        p.keepalive = u"25"_s;
        p.params.jc = 5;
        p.params.jmin = 24;
        p.params.jmax = 80;
        p.params.s1 = 36;
        p.params.s2 = 52;
        p.params.s3 = 24;
        p.params.s4 = 12;
        p.params.h1 = u"215000000-221000000"_s;
        p.params.h2 = u"734000000-741000000"_s;
        p.params.h3 = u"1290000000-1296000000"_s;
        p.params.h4 = u"1810000000-1818000000"_s;
        list.append(p);
    }

    {
        ObfuscationPreset p;
        p.id = u"awg15-quic"_s;
        p.name = u"AWG 1.5 QUIC / DNS Disguise"_s;
        p.summary = u"CPS I1/I2 signature pre-handshake packets mimicking QUIC initial and DNS traffic."_s;
        p.version = ProtocolVersion::Awg15;
        p.recommendedMtu = 1376;
        p.keepalive = u"25"_s;
        p.params.jc = 4;
        p.params.jmin = 48;
        p.params.jmax = 96;
        p.params.s1 = 22;
        p.params.s2 = 40;
        p.params.h1 = u"104857621"_s;
        p.params.h2 = u"214748319"_s;
        p.params.h3 = u"489213541"_s;
        p.params.h4 = u"912837465"_s;
        p.params.i1 = u"<b 0xc70000000108><r 8><b 0x0000449e><t><r 64>"_s;
        p.params.i2 = u"<r 2><b 0x81800001000100000000076578616d706c6503636f6d0000010001><c>"_s;
        list.append(p);
    }

    {
        ObfuscationPreset p;
        p.id = u"awg-heavy-dpi"_s;
        p.name = u"Aggressive DPI Resistance"_s;
        p.summary = u"Higher junk burst, larger init/response padding, CPS disguise, and v3.1 header protection."_s;
        p.version = ProtocolVersion::Awg31;
        p.recommendedMtu = 1280;
        p.keepalive = u"18-28"_s;
        p.params.jc = 8;
        p.params.jmin = 64;
        p.params.jmax = 180;
        p.params.s1 = 84;
        p.params.s2 = 110;
        p.params.s3 = 48;
        p.params.s4 = 24;
        p.params.h1 = u"312000000-325000000"_s;
        p.params.h2 = u"812000000-828000000"_s;
        p.params.h3 = u"1350000000-1365000000"_s;
        p.params.h4 = u"1890000000-1905000000"_s;
        p.params.i1 = u"<b 0xc30000000108><r 8><t><r 96>"_s;
        p.params.contentPaddingAddition = u"24-120"_s;
        p.params.rekeyAfterTime = u"90-115"_s;
        p.params.rekeyTimeout = u"3-6"_s;
        p.params.rejectAfterTime = u"140-170"_s;
        p.params.keepaliveTimeout = u"6-14"_s;
        p.params.maxHandshakeAttempts = u"15-20"_s;
        p.params.randomTrailers = u"on"_s;
        p.params.disableCookies = u"on"_s;
        list.append(p);
    }

    {
        ObfuscationPreset p;
        p.id = u"awg-low-latency"_s;
        p.name = u"Low-Overhead Interactive"_s;
        p.summary = u"Minimal per-packet transport overhead (S4=0) with clean handshake obfuscation for gaming/VoIP."_s;
        p.version = ProtocolVersion::Awg10;
        p.recommendedMtu = 1420;
        p.keepalive = u"20"_s;
        p.params.jc = 3;
        p.params.jmin = 12;
        p.params.jmax = 36;
        p.params.s1 = 18;
        p.params.s2 = 34;
        p.params.h1 = u"124578911"_s;
        p.params.h2 = u"354897123"_s;
        p.params.h3 = u"658974125"_s;
        p.params.h4 = u"987654321"_s;
        list.append(p);
    }

    {
        ObfuscationPreset p;
        p.id = u"vanilla-wg"_s;
        p.name = u"Vanilla WireGuard"_s;
        p.summary = u"Clears all AmneziaWG obfuscation extensions for standard WireGuard interoperability."_s;
        p.version = ProtocolVersion::WireGuard;
        p.recommendedMtu = 1420;
        p.keepalive = u"25"_s;
        list.append(p);
    }

    return list;
}

ObfuscationParams generateRandomizedParams(ProtocolVersion version) {
    ObfuscationParams p;
    if (version == ProtocolVersion::WireGuard) {
        return p;
    }

    p.jc = crypto::randomRange(3, 7);
    p.jmin = crypto::randomRange(16, 48);
    p.jmax = crypto::randomRange(*p.jmin + 16, 128);

    const bool useS3S4 = (version == ProtocolVersion::Awg20 || version == ProtocolVersion::Awg31);
    uint32_t s1 = 0, s2 = 0, s3 = 0, s4 = 0;
    for (int attempt = 0; attempt < 128; ++attempt) {
        s1 = crypto::randomRange(15, 140);
        s2 = crypto::randomRange(15, 140);
        s3 = useS3S4 ? crypto::randomRange(12, 60) : 0;
        s4 = useS3S4 ? crypto::randomRange(8, 28) : 0;
        if (!hasPacketSizeCollision(s1, s2, s3, s4)) {
            break;
        }
    }
    p.s1 = s1;
    p.s2 = s2;
    if (useS3S4) {
        p.s3 = s3;
        p.s4 = s4;
    }

    const bool useRanges = (version == ProtocolVersion::Awg20 || version == ProtocolVersion::Awg31);
    const auto headers = generateDisjointHeaderRanges(useRanges);
    p.h1 = headers[0].toString();
    p.h2 = headers[1].toString();
    p.h3 = headers[2].toString();
    p.h4 = headers[3].toString();

    if (version == ProtocolVersion::Awg15) {
        p.i1 = u"<b 0xc70000000108><r 8><t><r 48>"_s;
    }

    if (version == ProtocolVersion::Awg31) {
        if (auto hpk = crypto::generateRandomKey32B64()) {
            p.headerProtectionKey = *hpk;
        }
        p.contentPaddingAddition = u"10-100"_s;
        p.rekeyAfterTime = u"100-120"_s;
        p.rekeyTimeout = u"3-7"_s;
        p.rejectAfterTime = u"150-180"_s;
        p.keepaliveTimeout = u"5-15"_s;
        p.maxHandshakeAttempts = u"15-20"_s;
        p.randomTrailers = u"on"_s;
        p.disableCookies = u"on"_s;
    }

    return p;
}

} // namespace lethe::protocol
