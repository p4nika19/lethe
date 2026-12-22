#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <cstdint>
#include <expected>
#include <optional>

namespace lethe::protocol {

enum class ProtocolVersion {
    WireGuard = 0,
    Awg10 = 1,
    Awg15 = 2,
    Awg20 = 3,
    Awg31 = 4,
};

QString versionToDisplay(ProtocolVersion ver);
QString versionToTag(ProtocolVersion ver);

struct RangeValue {
    uint32_t min = 0;
    uint32_t max = 0;
    bool isRange = false;

    static std::expected<RangeValue, QString> parse(QStringView text);
    bool overlapsWith(const RangeValue& other) const;
    QString toString() const;
    bool operator==(const RangeValue& other) const = default;
};

struct CpsInspection {
    bool valid = true;
    int estimatedBytes = 0;
    int tokenCount = 0;
    QString error;
};

CpsInspection inspectCpsSignature(QStringView expression);

struct ObfuscationParams {
    // AWG 1.0
    std::optional<uint32_t> jc;
    std::optional<uint32_t> jmin;
    std::optional<uint32_t> jmax;
    std::optional<uint32_t> s1;
    std::optional<uint32_t> s2;
    QString h1;
    QString h2;
    QString h3;
    QString h4;

    // AWG 1.5 (CPS special junk signatures)
    QString i1;
    QString i2;
    QString i3;
    QString i4;
    QString i5;

    // AWG 2.0
    std::optional<uint32_t> s3;
    std::optional<uint32_t> s4;

    // AWG 3.1
    QString headerProtectionKey;
    QString contentPaddingAddition;
    QString rekeyAfterTime;
    QString rekeyTimeout;
    QString rejectAfterTime;
    QString keepaliveTimeout;
    QString maxHandshakeAttempts;
    QString randomTrailers; // "on" / "off" / ""
    QString disableCookies; // "on" / "off" / ""

    bool hasAnyAwgParams() const;
    ProtocolVersion detectVersion() const;

    QJsonObject toJson() const;
    static ObfuscationParams fromJson(const QJsonObject& obj);

    bool operator==(const ObfuscationParams& other) const = default;
};

struct InterfaceSection {
    QString privateKey;
    QStringList addresses;
    QStringList dnsServers;
    int mtu = 1376;
    std::optional<uint16_t> listenPort;
    QString table;
    ObfuscationParams obfuscation;

    bool operator==(const InterfaceSection& other) const = default;
};

struct PeerSection {
    QString publicKey;
    QString presharedKey;
    QString endpointHost;
    uint16_t endpointPort = 55424;
    QStringList allowedIps = {QStringLiteral("0.0.0.0/0"), QStringLiteral("::/0")};
    QString persistentKeepalive = QStringLiteral("25");

    QString endpointString() const;
    bool hasCustomAllowedIps() const;

    bool operator==(const PeerSection& other) const = default;
};

struct PacketAnatomy {
    int initBytes = 148;
    int responseBytes = 92;
    int cookieBytes = 64;
    int transportOverheadBytes = 32;
    int maxPaddingBytes = 0;
    int recommendedMtu = 1420;
    bool hasSizeCollision = false;
};

struct ValidationIssue {
    bool isError = true;
    QString field;
    QString message;
};

struct ValidationReport {
    bool valid = true;
    ProtocolVersion detectedVersion = ProtocolVersion::WireGuard;
    PacketAnatomy anatomy;
    QList<ValidationIssue> issues;

    QStringList errorMessages() const;
    QStringList warningMessages() const;
};

struct TunnelConfig {
    QString name;
    InterfaceSection iface;
    PeerSection peer;

    ProtocolVersion detectVersion() const;
    PacketAnatomy computePacketAnatomy() const;
    ValidationReport validate() const;

    QJsonObject toJson() const;
    static TunnelConfig fromJson(const QJsonObject& obj);

    bool operator==(const TunnelConfig& other) const = default;
};

struct UapiPeerStatus {
    QString publicKeyB64;
    QString endpoint;
    quint64 rxBytes = 0;
    quint64 txBytes = 0;
    qint64 lastHandshakeMs = 0;
    QStringList allowedIps;
};

struct UapiDeviceStatus {
    int errCode = 0;
    uint16_t listenPort = 0;
    uint32_t fwmark = 0;
    QList<UapiPeerStatus> peers;
};

bool parseBoolFlag(QStringView value);

std::expected<TunnelConfig, QString> parseWgConf(QStringView text, QStringView fallbackName = {});
QString serializeWgConf(const TunnelConfig& cfg);

std::expected<QByteArray, QString> serializeUapiInterface(
    const TunnelConfig& cfg,
    bool replacePeers = true,
    uint32_t fwmark = 0);
std::expected<QByteArray, QString> serializeUapiPeer(
    const TunnelConfig& cfg,
    QStringView resolvedEndpointIp,
    const QStringList& overrideAllowedIps = {});
std::expected<QByteArray, QString> serializeUapiRemovePeer(QStringView publicKeyB64);
std::expected<UapiDeviceStatus, QString> parseUapiStatus(QByteArrayView rawResponse);

} // namespace lethe::protocol
