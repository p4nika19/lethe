#pragma once

#include <QHostAddress>
#include <QList>
#include <QString>
#include <QStringView>

#include <cstdint>
#include <expected>
#include <utility>

namespace lethe::net {

enum class IpFamily {
    IPv4,
    IPv6,
};

struct IpPrefix {
    IpFamily family = IpFamily::IPv4;
    QHostAddress network;
    int prefixLength = 0;

    bool isDefaultRoute() const;
    bool isPrivateOrLinkLocal() const;
    bool contains(const QHostAddress& addr) const;
    bool containsPrefix(const IpPrefix& other) const;
    std::pair<IpPrefix, IpPrefix> splitHalves() const;
    QString toString() const;

    bool operator==(const IpPrefix& other) const = default;
};

struct Endpoint {
    QString host;
    uint16_t port = 0;
    bool isIpv6Literal = false;

    QString toString() const;
    bool operator==(const Endpoint& other) const = default;
};

std::expected<IpPrefix, QString> parsePrefix(QStringView text);
std::expected<Endpoint, QString> parseEndpoint(QStringView text);

QList<IpPrefix> mergePrefixes(const QList<IpPrefix>& prefixes);
QList<IpPrefix> subtractExcluded(const QList<IpPrefix>& allowed, const QList<IpPrefix>& excluded);
QList<IpPrefix> rfc1918AndLocalPrefixes();

} // namespace lethe::net
