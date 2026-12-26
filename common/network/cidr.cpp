#include "common/network/cidr.h"

#include <algorithm>
#include <array>

namespace lethe::net {

using namespace Qt::StringLiterals;

namespace {

uint32_t ipv4Mask(int prefixLen) {
    if (prefixLen <= 0) {
        return 0U;
    }
    if (prefixLen >= 32) {
        return 0xFFFFFFFFU;
    }
    return 0xFFFFFFFFU << static_cast<unsigned>(32 - prefixLen);
}

Q_IPV6ADDR maskIpv6(Q_IPV6ADDR addr, int prefixLen) {
    Q_IPV6ADDR out{};
    const int fullBytes = std::clamp(prefixLen / 8, 0, 16);
    const int remBits = prefixLen % 8;
    for (int i = 0; i < fullBytes; ++i) {
        out[i] = addr[i];
    }
    if (fullBytes < 16 && remBits > 0) {
        const auto mask = static_cast<quint8>(0xFFU << static_cast<unsigned>(8 - remBits));
        out[fullBytes] = static_cast<quint8>(addr[fullBytes] & mask);
    }
    return out;
}

void setBitIpv6(Q_IPV6ADDR& addr, int bitIndex) {
    if (bitIndex < 0 || bitIndex >= 128) {
        return;
    }
    const int byteIdx = bitIndex / 8;
    const unsigned bitInByte = static_cast<unsigned>(7 - (bitIndex % 8));
    addr[byteIdx] = static_cast<quint8>(addr[byteIdx] | (1U << bitInByte));
}

bool areAdjacentSiblings(const IpPrefix& a, const IpPrefix& b) {
    if (a.family != b.family || a.prefixLength != b.prefixLength || a.prefixLength <= 0) {
        return false;
    }
    const int parentLen = a.prefixLength - 1;
    if (a.family == IpFamily::IPv4) {
        const uint32_t na = a.network.toIPv4Address();
        const uint32_t nb = b.network.toIPv4Address();
        const uint32_t parentMask = ipv4Mask(parentLen);
        const uint32_t diffBit = 1U << static_cast<unsigned>(32 - a.prefixLength);
        return (na & parentMask) == (nb & parentMask) && ((na ^ nb) == diffBit);
    }
    const auto ba = a.network.toIPv6Address();
    const auto bb = b.network.toIPv6Address();
    const auto ma = maskIpv6(ba, parentLen);
    const auto mb = maskIpv6(bb, parentLen);
    for (int i = 0; i < 16; ++i) {
        if (ma[i] != mb[i]) {
            return false;
        }
    }
    const int bitIdx = a.prefixLength - 1;
    const int byteIdx = bitIdx / 8;
    const auto diffBit = static_cast<quint8>(1U << static_cast<unsigned>(7 - (bitIdx % 8)));
    return static_cast<quint8>(ba[byteIdx] ^ bb[byteIdx]) == diffBit;
}

IpPrefix parentPrefix(const IpPrefix& p) {
    IpPrefix out = p;
    out.prefixLength = p.prefixLength - 1;
    if (out.family == IpFamily::IPv4) {
        out.network = QHostAddress(out.network.toIPv4Address() & ipv4Mask(out.prefixLength));
    } else {
        out.network = QHostAddress(maskIpv6(out.network.toIPv6Address(), out.prefixLength));
    }
    return out;
}

bool compareNetworkOrder(const IpPrefix& a, const IpPrefix& b) {
    if (a.family != b.family) {
        return a.family < b.family;
    }
    if (a.family == IpFamily::IPv4) {
        const uint32_t na = a.network.toIPv4Address();
        const uint32_t nb = b.network.toIPv4Address();
        if (na != nb) {
            return na < nb;
        }
        return a.prefixLength < b.prefixLength;
    }
    const auto ba = a.network.toIPv6Address();
    const auto bb = b.network.toIPv6Address();
    for (int i = 0; i < 16; ++i) {
        if (ba[i] != bb[i]) {
            return ba[i] < bb[i];
        }
    }
    return a.prefixLength < b.prefixLength;
}

QList<IpPrefix> subtractSingle(const IpPrefix& base, const IpPrefix& excl) {
    if (base.family != excl.family) {
        return {base};
    }
    if (excl.containsPrefix(base)) {
        return {};
    }
    if (!base.containsPrefix(excl)) {
        return {base};
    }

    QList<IpPrefix> result;
    IpPrefix current = base;
    while (current.prefixLength < excl.prefixLength) {
        const auto [left, right] = current.splitHalves();
        if (left.containsPrefix(excl)) {
            result.append(right);
            current = left;
        } else {
            result.append(left);
            current = right;
        }
    }
    return result;
}

} // namespace

bool IpPrefix::isDefaultRoute() const {
    return prefixLength == 0;
}

bool IpPrefix::contains(const QHostAddress& addr) const {
    if (family == IpFamily::IPv4) {
        bool ok = false;
        const uint32_t target = addr.toIPv4Address(&ok);
        if (!ok) {
            return false;
        }
        const uint32_t net = network.toIPv4Address();
        const uint32_t mask = ipv4Mask(prefixLength);
        return (target & mask) == (net & mask);
    }

    if (addr.protocol() != QAbstractSocket::IPv6Protocol) {
        return false;
    }
    const auto target = maskIpv6(addr.toIPv6Address(), prefixLength);
    const auto net = maskIpv6(network.toIPv6Address(), prefixLength);
    for (int i = 0; i < 16; ++i) {
        if (target[i] != net[i]) {
            return false;
        }
    }
    return true;
}

bool IpPrefix::containsPrefix(const IpPrefix& other) const {
    if (family != other.family || prefixLength > other.prefixLength) {
        return false;
    }
    return contains(other.network);
}

std::pair<IpPrefix, IpPrefix> IpPrefix::splitHalves() const {
    const int maxBits = (family == IpFamily::IPv4) ? 32 : 128;
    if (prefixLength >= maxBits) {
        return {*this, *this};
    }

    IpPrefix left = *this;
    left.prefixLength = prefixLength + 1;

    IpPrefix right = *this;
    right.prefixLength = prefixLength + 1;

    if (family == IpFamily::IPv4) {
        const uint32_t net = network.toIPv4Address();
        const uint32_t bit = 1U << static_cast<unsigned>(31 - prefixLength);
        right.network = QHostAddress(net | bit);
    } else {
        auto bytes = network.toIPv6Address();
        setBitIpv6(bytes, prefixLength);
        right.network = QHostAddress(bytes);
    }
    return {left, right};
}

bool IpPrefix::isPrivateOrLinkLocal() const {
    for (const auto& local : rfc1918AndLocalPrefixes()) {
        if (local.containsPrefix(*this)) {
            return true;
        }
    }
    return false;
}

QString IpPrefix::toString() const {
    return u"%1/%2"_s.arg(network.toString()).arg(prefixLength);
}

QString Endpoint::toString() const {
    if (isIpv6Literal || host.contains(u':')) {
        return u"[%1]:%2"_s.arg(host).arg(port);
    }
    return u"%1:%2"_s.arg(host).arg(port);
}

std::expected<IpPrefix, QString> parsePrefix(QStringView text) {
    const QString trimmed = text.trimmed().toString();
    if (trimmed.isEmpty()) {
        return std::unexpected(u"Empty IP/CIDR entry"_s);
    }

    const qsizetype slash = trimmed.indexOf(u'/');
    const QString ipPart = (slash >= 0) ? trimmed.left(slash).trimmed() : trimmed;
    QHostAddress addr;
    if (!addr.setAddress(ipPart)) {
        return std::unexpected(u"Invalid IP address: '%1'"_s.arg(ipPart));
    }

    IpPrefix prefix;
    int maxBits = 32;
    if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
        prefix.family = IpFamily::IPv4;
        maxBits = 32;
    } else if (addr.protocol() == QAbstractSocket::IPv6Protocol) {
        prefix.family = IpFamily::IPv6;
        maxBits = 128;
    } else {
        return std::unexpected(u"Unsupported IP address family: '%1'"_s.arg(ipPart));
    }

    int len = maxBits;
    if (slash >= 0) {
        bool ok = false;
        len = trimmed.mid(slash + 1).trimmed().toInt(&ok);
        if (!ok || len < 0 || len > maxBits) {
            return std::unexpected(u"Invalid CIDR prefix length in '%1'"_s.arg(trimmed));
        }
    }

    prefix.prefixLength = len;
    if (prefix.family == IpFamily::IPv4) {
        prefix.network = QHostAddress(addr.toIPv4Address() & ipv4Mask(len));
    } else {
        prefix.network = QHostAddress(maskIpv6(addr.toIPv6Address(), len));
    }
    return prefix;
}

std::expected<Endpoint, QString> parseEndpoint(QStringView text) {
    for (const QChar ch : text) {
        const ushort u = ch.unicode();
        if (u < 0x20U || u == 0x7FU) {
            return std::unexpected(u"Endpoint contains invalid control characters"_s);
        }
    }
    const QString trimmed = text.trimmed().toString();
    if (trimmed.isEmpty()) {
        return std::unexpected(u"Endpoint cannot be empty"_s);
    }

    QString host;
    QString portStr;
    bool isIpv6 = false;

    if (trimmed.startsWith(u'[')) {
        const qsizetype closeBracket = trimmed.indexOf(u']');
        if (closeBracket < 2 || closeBracket + 2 > trimmed.size() || trimmed[closeBracket + 1] != u':') {
            return std::unexpected(u"Malformed IPv6 endpoint '%1' (expected [addr]:port)"_s.arg(trimmed));
        }
        host = trimmed.mid(1, closeBracket - 1).trimmed();
        portStr = trimmed.mid(closeBracket + 2).trimmed();
        QHostAddress v6;
        if (!v6.setAddress(host) || v6.protocol() != QAbstractSocket::IPv6Protocol) {
            return std::unexpected(u"Invalid IPv6 literal '%1' in endpoint"_s.arg(host));
        }
        isIpv6 = true;
    } else {
        const qsizetype colon = trimmed.lastIndexOf(u':');
        if (colon <= 0 || trimmed.indexOf(u':') != colon) {
            return std::unexpected(u"Malformed endpoint '%1' (expected host:port)"_s.arg(trimmed));
        }
        host = trimmed.left(colon).trimmed();
        portStr = trimmed.mid(colon + 1).trimmed();
    }

    if (host.isEmpty() || host.startsWith(u'-')) {
        return std::unexpected(u"Invalid endpoint host '%1'"_s.arg(host));
    }
    for (const QChar ch : host) {
        const ushort u = ch.unicode();
        if (u <= 0x20U || u == 0x7FU || ch == u'/' || ch == u'\\' || ch == u';' || ch == u'"' || ch == u'\'') {
            return std::unexpected(u"Invalid character in endpoint host '%1'"_s.arg(host));
        }
    }

    bool ok = false;
    const uint portVal = portStr.toUInt(&ok);
    if (!ok || portVal == 0 || portVal > 65535) {
        return std::unexpected(u"Endpoint port must be in 1..65535 (got '%1')"_s.arg(portStr));
    }

    return Endpoint{host, static_cast<uint16_t>(portVal), isIpv6};
}

QList<IpPrefix> mergePrefixes(const QList<IpPrefix>& prefixes) {
    if (prefixes.size() <= 1) {
        return prefixes;
    }
    QList<IpPrefix> sorted = prefixes;
    std::sort(sorted.begin(), sorted.end(), compareNetworkOrder);

    // Drop exact duplicates and prefixes subsumed by a preceding broader prefix
    QList<IpPrefix> stack;
    stack.reserve(sorted.size());
    for (const auto& item : sorted) {
        if (!stack.isEmpty() && stack.last().containsPrefix(item)) {
            continue;
        }
        stack.append(item);
        // Iteratively collapse adjacent sibling halves into their parent prefix
        while (stack.size() >= 2 && areAdjacentSiblings(stack[stack.size() - 2], stack.last())) {
            const IpPrefix merged = parentPrefix(stack[stack.size() - 2]);
            stack.removeLast();
            stack.last() = merged;
        }
    }
    return stack;
}

QList<IpPrefix> subtractExcluded(const QList<IpPrefix>& allowed, const QList<IpPrefix>& excluded) {
    QList<IpPrefix> current = mergePrefixes(allowed);
    const QList<IpPrefix> cleanExcluded = mergePrefixes(excluded);
    for (const auto& excl : cleanExcluded) {
        QList<IpPrefix> next;
        for (const auto& item : current) {
            next.append(subtractSingle(item, excl));
        }
        current = std::move(next);
    }

    current = mergePrefixes(current);
    std::sort(current.begin(), current.end(), [](const IpPrefix& a, const IpPrefix& b) {
        if (a.family != b.family) {
            return a.family < b.family;
        }
        if (a.prefixLength != b.prefixLength) {
            return a.prefixLength < b.prefixLength;
        }
        if (a.family == IpFamily::IPv4) {
            return a.network.toIPv4Address() < b.network.toIPv4Address();
        }
        const auto ba = a.network.toIPv6Address();
        const auto bb = b.network.toIPv6Address();
        for (int i = 0; i < 16; ++i) {
            if (ba[i] != bb[i]) {
                return ba[i] < bb[i];
            }
        }
        return false;
    });
    return current;
}

QList<IpPrefix> rfc1918AndLocalPrefixes() {
    static const QList<IpPrefix> prefixes = [] {
        const QStringList raw = {
            u"10.0.0.0/8"_s,
            u"100.64.0.0/10"_s,
            u"127.0.0.0/8"_s,
            u"169.254.0.0/16"_s,
            u"172.16.0.0/12"_s,
            u"192.168.0.0/16"_s,
            u"224.0.0.0/4"_s,
            u"255.255.255.255/32"_s,
            u"::1/128"_s,
            u"fc00::/7"_s,
            u"fe80::/10"_s,
            u"ff00::/8"_s,
        };
        QList<IpPrefix> out;
        out.reserve(raw.size());
        for (const auto& r : raw) {
            if (auto parsed = parsePrefix(r)) {
                out.append(*parsed);
            }
        }
        return out;
    }();
    return prefixes;
}

} // namespace lethe::net
