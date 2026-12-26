#include "common/ipc/ipc_protocol.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>

#include <unistd.h>
#include <algorithm>

namespace lethe::ipc {

using namespace Qt::StringLiterals;

namespace {

QStringList jsonArrayToStringList(const QJsonArray& arr) {
    QStringList out;
    out.reserve(arr.size());
    for (const auto& v : arr) {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty()) {
            out.append(s);
        }
    }
    return out;
}

} // namespace

QString stateToString(TunnelState state) {
    switch (state) {
    case TunnelState::Disconnected:
        return u"disconnected"_s;
    case TunnelState::Connecting:
        return u"connecting"_s;
    case TunnelState::Handshaking:
        return u"handshaking"_s;
    case TunnelState::Connected:
        return u"connected"_s;
    case TunnelState::Reconnecting:
        return u"reconnecting"_s;
    case TunnelState::Disconnecting:
        return u"disconnecting"_s;
    case TunnelState::Error:
        return u"error"_s;
    }
    return u"disconnected"_s;
}

TunnelState stateFromString(QStringView str) {
    const QString lower = str.trimmed().toString().toLower();
    if (lower == u"connecting"_s) return TunnelState::Connecting;
    if (lower == u"handshaking"_s) return TunnelState::Handshaking;
    if (lower == u"connected"_s) return TunnelState::Connected;
    if (lower == u"reconnecting"_s) return TunnelState::Reconnecting;
    if (lower == u"disconnecting"_s) return TunnelState::Disconnecting;
    if (lower == u"error"_s) return TunnelState::Error;
    return TunnelState::Disconnected;
}

QJsonObject SplitTunnelPolicy::toJson() const {
    QJsonObject obj;
    obj.insert(u"mode"_s, static_cast<int>(mode));
    obj.insert(u"cidrs"_s, QJsonArray::fromStringList(cidrs));
    obj.insert(u"domains"_s, QJsonArray::fromStringList(domains));
    obj.insert(u"resolvedDomainIps"_s, QJsonArray::fromStringList(resolvedDomainIps));
    obj.insert(u"excludedApps"_s, QJsonArray::fromStringList(excludedApps));
    obj.insert(u"appCgroups"_s, QJsonArray::fromStringList(appCgroups));
    obj.insert(u"bypassLan"_s, bypassLan);
    return obj;
}

SplitTunnelPolicy SplitTunnelPolicy::fromJson(const QJsonObject& obj) {
    SplitTunnelPolicy p;
    const int modeInt = obj.value(u"mode"_s).toInt(0);
    p.mode = (modeInt >= 0 && modeInt <= 2) ? static_cast<SplitTunnelMode>(modeInt)
                                            : SplitTunnelMode::AllTraffic;
    p.cidrs = jsonArrayToStringList(obj.value(u"cidrs"_s).toArray());
    p.domains = jsonArrayToStringList(obj.value(u"domains"_s).toArray());
    p.resolvedDomainIps = jsonArrayToStringList(obj.value(u"resolvedDomainIps"_s).toArray());
    p.excludedApps = jsonArrayToStringList(obj.value(u"excludedApps"_s).toArray());
    p.appCgroups = jsonArrayToStringList(obj.value(u"appCgroups"_s).toArray());
    p.bypassLan = obj.value(u"bypassLan"_s).toBool(true);
    return p;
}

QJsonObject KillSwitchPolicy::toJson() const {
    QJsonObject obj;
    obj.insert(u"enabled"_s, enabled);
    obj.insert(u"strictMode"_s, strictMode);
    obj.insert(u"allowLan"_s, allowLan);
    obj.insert(u"blockIpv6Leaks"_s, blockIpv6Leaks);
    obj.insert(u"blockDnsLeaks"_s, blockDnsLeaks);
    return obj;
}

KillSwitchPolicy KillSwitchPolicy::fromJson(const QJsonObject& obj) {
    KillSwitchPolicy p;
    p.enabled = obj.value(u"enabled"_s).toBool(false);
    p.strictMode = obj.value(u"strictMode"_s).toBool(false);
    p.allowLan = obj.value(u"allowLan"_s).toBool(true);
    p.blockIpv6Leaks = obj.value(u"blockIpv6Leaks"_s).toBool(true);
    p.blockDnsLeaks = obj.value(u"blockDnsLeaks"_s).toBool(true);
    return p;
}

QJsonObject ActivateRequest::toJson() const {
    QJsonObject obj;
    obj.insert(u"profileId"_s, profileId);
    obj.insert(u"interfaceName"_s, interfaceName);
    obj.insert(u"config"_s, config.toJson());
    obj.insert(u"splitTunnel"_s, splitTunnel.toJson());
    obj.insert(u"killSwitch"_s, killSwitch.toJson());
    obj.insert(u"simulateBackend"_s, simulateBackend);
    return obj;
}

ActivateRequest ActivateRequest::fromJson(const QJsonObject& obj) {
    ActivateRequest r;
    r.profileId = obj.value(u"profileId"_s).toString();
    r.interfaceName = obj.value(u"interfaceName"_s).toString(u"lethe0"_s);
    r.config = protocol::TunnelConfig::fromJson(obj.value(u"config"_s).toObject());
    r.splitTunnel = SplitTunnelPolicy::fromJson(obj.value(u"splitTunnel"_s).toObject());
    r.killSwitch = KillSwitchPolicy::fromJson(obj.value(u"killSwitch"_s).toObject());
    r.simulateBackend = obj.value(u"simulateBackend"_s).toBool(false);
    return r;
}

QJsonObject TelemetrySnapshot::toJson() const {
    QJsonObject obj;
    obj.insert(u"state"_s, stateToString(state));
    obj.insert(u"activeProfileId"_s, activeProfileId);
    obj.insert(u"activeProfileName"_s, activeProfileName);
    obj.insert(u"interfaceName"_s, interfaceName);
    obj.insert(u"backendName"_s, backendName);
    obj.insert(u"endpoint"_s, endpoint);
    obj.insert(u"assignedIp"_s, assignedIp);
    obj.insert(u"protocolVersion"_s, protocolVersion);
    obj.insert(u"rxBytes"_s, static_cast<qint64>(rxBytes));
    obj.insert(u"txBytes"_s, static_cast<qint64>(txBytes));
    obj.insert(u"rxBytesPerSec"_s, rxBytesPerSec);
    obj.insert(u"txBytesPerSec"_s, txBytesPerSec);
    obj.insert(u"connectedSinceMs"_s, connectedSinceMs);
    obj.insert(u"lastHandshakeMs"_s, lastHandshakeMs);
    obj.insert(u"latencyMs"_s, latencyMs);
    obj.insert(u"killSwitchArmed"_s, killSwitchArmed);
    obj.insert(u"lastError"_s, lastError);
    return obj;
}

TelemetrySnapshot TelemetrySnapshot::fromJson(const QJsonObject& obj) {
    TelemetrySnapshot s;
    s.state = stateFromString(obj.value(u"state"_s).toString());
    s.activeProfileId = obj.value(u"activeProfileId"_s).toString();
    s.activeProfileName = obj.value(u"activeProfileName"_s).toString();
    s.interfaceName = obj.value(u"interfaceName"_s).toString();
    s.backendName = obj.value(u"backendName"_s).toString();
    s.endpoint = obj.value(u"endpoint"_s).toString();
    s.assignedIp = obj.value(u"assignedIp"_s).toString();
    s.protocolVersion = obj.value(u"protocolVersion"_s).toString();
    s.rxBytes = static_cast<quint64>(std::max<qint64>(0, obj.value(u"rxBytes"_s).toInteger(0)));
    s.txBytes = static_cast<quint64>(std::max<qint64>(0, obj.value(u"txBytes"_s).toInteger(0)));
    s.rxBytesPerSec = obj.value(u"rxBytesPerSec"_s).toDouble(0.0);
    s.txBytesPerSec = obj.value(u"txBytesPerSec"_s).toDouble(0.0);
    s.connectedSinceMs = obj.value(u"connectedSinceMs"_s).toInteger(0);
    s.lastHandshakeMs = obj.value(u"lastHandshakeMs"_s).toInteger(0);
    s.latencyMs = obj.value(u"latencyMs"_s).toInt(-1);
    s.killSwitchArmed = obj.value(u"killSwitchArmed"_s).toBool(false);
    s.lastError = obj.value(u"lastError"_s).toString();
    return s;
}

QJsonObject EnvironmentCheck::toJson() const {
    return QJsonObject{
        {u"name"_s, name},
        {u"ok"_s, ok},
        {u"detail"_s, detail},
    };
}

EnvironmentCheck EnvironmentCheck::fromJson(const QJsonObject& obj) {
    return EnvironmentCheck{
        obj.value(u"name"_s).toString(),
        obj.value(u"ok"_s).toBool(false),
        obj.value(u"detail"_s).toString(),
    };
}

QJsonObject DoctorReport::toJson() const {
    QJsonArray arr;
    for (const auto& c : checks) {
        arr.append(c.toJson());
    }
    return QJsonObject{
        {u"daemonReachable"_s, daemonReachable},
        {u"daemonPrivileged"_s, daemonPrivileged},
        {u"activeBackend"_s, activeBackend},
        {u"amneziaWgGoPath"_s, amneziaWgGoPath},
        {u"kernelAwgAvailable"_s, kernelAwgAvailable},
        {u"tunDeviceAvailable"_s, tunDeviceAvailable},
        {u"systemdResolvedAvailable"_s, systemdResolvedAvailable},
        {u"nftablesAvailable"_s, nftablesAvailable},
        {u"iptablesAvailable"_s, iptablesAvailable},
        {u"checks"_s, arr},
    };
}

DoctorReport DoctorReport::fromJson(const QJsonObject& obj) {
    DoctorReport r;
    r.daemonReachable = obj.value(u"daemonReachable"_s).toBool(false);
    r.daemonPrivileged = obj.value(u"daemonPrivileged"_s).toBool(false);
    r.activeBackend = obj.value(u"activeBackend"_s).toString();
    r.amneziaWgGoPath = obj.value(u"amneziaWgGoPath"_s).toString();
    r.kernelAwgAvailable = obj.value(u"kernelAwgAvailable"_s).toBool(false);
    r.tunDeviceAvailable = obj.value(u"tunDeviceAvailable"_s).toBool(false);
    r.systemdResolvedAvailable = obj.value(u"systemdResolvedAvailable"_s).toBool(false);
    r.nftablesAvailable = obj.value(u"nftablesAvailable"_s).toBool(false);
    r.iptablesAvailable = obj.value(u"iptablesAvailable"_s).toBool(false);
    for (const auto& v : obj.value(u"checks"_s).toArray()) {
        r.checks.append(EnvironmentCheck::fromJson(v.toObject()));
    }
    return r;
}

QString systemDaemonSocketPath() {
    return u"/run/lethed/daemon.sock"_s;
}

QString userDaemonSocketPath() {
    const QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (!runtimeDir.isEmpty()) {
        return QDir(runtimeDir).filePath(u"lethed.sock"_s);
    }
    return u"/tmp/lethed-%1/daemon.sock"_s.arg(static_cast<qulonglong>(::getuid()));
}

QStringList candidateSocketPaths() {
    return {systemDaemonSocketPath(), userDaemonSocketPath()};
}

bool isValidTunnelInterfaceName(QStringView name) {
    const QString s = name.trimmed().toString();
    static const QRegularExpression re(uR"(^[A-Za-z0-9_-]{1,15}$)"_s);
    return re.match(s).hasMatch();
}

QString sanitizeCgroupRelPath(QStringView raw) {
    QString s = raw.trimmed().toString();
    while (s.startsWith(u'/')) {
        s.remove(0, 1);
    }
    while (s.endsWith(u'/')) {
        s.chop(1);
    }
    // Collapse consecutive slashes so cgroupv2 level count matches nftables
    while (s.contains(u"//"_s)) {
        s.replace(u"//"_s, u"/"_s);
    }
    if (s.isEmpty() || s.contains(u".."_s)) {
        return {};
    }
    static const QRegularExpression valid(uR"(^[A-Za-z0-9._/@:\\-]+$)"_s);
    if (!valid.match(s).hasMatch()) {
        return {};
    }
    return s;
}

QByteArray encodeFrame(const QJsonObject& message) {
    QByteArray line = QJsonDocument(message).toJson(QJsonDocument::Compact);
    line.append('\n');
    return line;
}

std::expected<QJsonObject, QString> decodeFrame(const QByteArray& line) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(line.trimmed(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return std::unexpected(u"Malformed IPC JSON frame: %1"_s.arg(err.errorString()));
    }
    return doc.object();
}

} // namespace lethe::ipc
