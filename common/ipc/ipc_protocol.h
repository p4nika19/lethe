#pragma once

#include "common/protocol/awg_config.h"

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <expected>

namespace lethe::ipc {

enum class TunnelState {
    Disconnected = 0,
    Connecting = 1,
    Handshaking = 2,
    Connected = 3,
    Reconnecting = 4,
    Disconnecting = 5,
    Error = 6,
};

QString stateToString(TunnelState state);
TunnelState stateFromString(QStringView str);

enum class SplitTunnelMode {
    AllTraffic = 0,
    IncludeOnly = 1,
    ExcludeListed = 2,
};

struct SplitTunnelPolicy {
    SplitTunnelMode mode = SplitTunnelMode::AllTraffic;
    QStringList cidrs;
    QStringList domains;
    QStringList resolvedDomainIps;
    QStringList excludedApps; // Permanent executable paths (e.g. /usr/lib/firefox/firefox) bypassed via cgroup v2
    QStringList appCgroups;   // Optional raw cgroup v2 slice/unit paths
    bool bypassLan = true;

    QJsonObject toJson() const;
    static SplitTunnelPolicy fromJson(const QJsonObject& obj);
};

struct KillSwitchPolicy {
    bool enabled = false;
    bool strictMode = false; // stays armed even when disconnected
    bool allowLan = true;
    bool blockIpv6Leaks = true;
    bool blockDnsLeaks = true;

    QJsonObject toJson() const;
    static KillSwitchPolicy fromJson(const QJsonObject& obj);
};

struct ActivateRequest {
    QString profileId;
    QString interfaceName = QStringLiteral("lethe0");
    protocol::TunnelConfig config;
    SplitTunnelPolicy splitTunnel;
    KillSwitchPolicy killSwitch;
    bool simulateBackend = false;

    QJsonObject toJson() const;
    static ActivateRequest fromJson(const QJsonObject& obj);
};

struct TelemetrySnapshot {
    TunnelState state = TunnelState::Disconnected;
    QString activeProfileId;
    QString activeProfileName;
    QString interfaceName;
    QString backendName;
    QString endpoint;
    QString assignedIp;
    QString protocolVersion;
    quint64 rxBytes = 0;
    quint64 txBytes = 0;
    double rxBytesPerSec = 0.0;
    double txBytesPerSec = 0.0;
    qint64 connectedSinceMs = 0;
    qint64 lastHandshakeMs = 0;
    int latencyMs = -1;
    bool killSwitchArmed = false;
    QString lastError;

    QJsonObject toJson() const;
    static TelemetrySnapshot fromJson(const QJsonObject& obj);
};

struct EnvironmentCheck {
    QString name;
    bool ok = false;
    QString detail;

    QJsonObject toJson() const;
    static EnvironmentCheck fromJson(const QJsonObject& obj);
};

struct DoctorReport {
    bool daemonReachable = false;
    bool daemonPrivileged = false;
    QString activeBackend;
    QString amneziaWgGoPath;
    bool kernelAwgAvailable = false;
    bool tunDeviceAvailable = false;
    bool systemdResolvedAvailable = false;
    bool nftablesAvailable = false;
    bool iptablesAvailable = false;
    QList<EnvironmentCheck> checks;

    QJsonObject toJson() const;
    static DoctorReport fromJson(const QJsonObject& obj);
};

QString systemDaemonSocketPath();
QString userDaemonSocketPath();
QStringList candidateSocketPaths();

bool isValidTunnelInterfaceName(QStringView name);
QString sanitizeCgroupRelPath(QStringView raw);

QByteArray encodeFrame(const QJsonObject& message);
std::expected<QJsonObject, QString> decodeFrame(const QByteArray& line);

} // namespace lethe::ipc
