#pragma once

#include "common/ipc/ipc_protocol.h"

#include <QJsonObject>
#include <QString>

namespace lethe::core {

struct AppSettings {
    QString theme = QStringLiteral("dark"); // "dark" | "light"
    QString language = QStringLiteral("auto"); // "auto" | "ru" | "en"
    QString interfaceName = QStringLiteral("lethe0");
    bool autoReconnect = true;
    bool failoverEnabled = false;
    bool handshakeWatchdog = true;
    int handshakeStaleSec = 180;
    bool minimizeToTray = true;
    bool launchAtLogin = false;
    bool connectOnLaunch = false;
    bool simulationMode = false;
    bool useBitsPerSecond = false;
    QString lastProfileId;

    ipc::KillSwitchPolicy killSwitch;
    ipc::SplitTunnelPolicy splitTunnel;

    QJsonObject toJson() const;
    static AppSettings fromJson(const QJsonObject& obj);

    static QString defaultSettingsPath();
    static AppSettings load(const QString& path = {});
    bool save(const QString& path = {}) const;
};

} // namespace lethe::core
