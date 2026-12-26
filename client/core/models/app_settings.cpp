#include "client/core/models/app_settings.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace lethe::core {

using namespace Qt::StringLiterals;

QJsonObject AppSettings::toJson() const {
    return QJsonObject{
        {u"theme"_s, theme},
        {u"language"_s, language},
        {u"interfaceName"_s, interfaceName},
        {u"autoReconnect"_s, autoReconnect},
        {u"failoverEnabled"_s, failoverEnabled},
        {u"handshakeWatchdog"_s, handshakeWatchdog},
        {u"handshakeStaleSec"_s, handshakeStaleSec},
        {u"minimizeToTray"_s, minimizeToTray},
        {u"launchAtLogin"_s, launchAtLogin},
        {u"connectOnLaunch"_s, connectOnLaunch},
        {u"simulationMode"_s, simulationMode},
        {u"useBitsPerSecond"_s, useBitsPerSecond},
        {u"lastProfileId"_s, lastProfileId},
        {u"killSwitch"_s, killSwitch.toJson()},
        {u"splitTunnel"_s, splitTunnel.toJson()},
    };
}

AppSettings AppSettings::fromJson(const QJsonObject& obj) {
    AppSettings s;
    s.theme = obj.value(u"theme"_s).toString(u"dark"_s);
    s.language = obj.value(u"language"_s).toString(u"auto"_s);
    const QString rawIf = obj.value(u"interfaceName"_s).toString(u"lethe0"_s).trimmed();
    s.interfaceName = ipc::isValidTunnelInterfaceName(rawIf) ? rawIf : u"lethe0"_s;
    s.autoReconnect = obj.value(u"autoReconnect"_s).toBool(true);
    s.failoverEnabled = obj.value(u"failoverEnabled"_s).toBool(false);
    s.handshakeWatchdog = obj.value(u"handshakeWatchdog"_s).toBool(true);
    s.handshakeStaleSec = std::clamp(obj.value(u"handshakeStaleSec"_s).toInt(180), 60, 900);
    s.minimizeToTray = obj.value(u"minimizeToTray"_s).toBool(true);
    s.launchAtLogin = obj.value(u"launchAtLogin"_s).toBool(false);
    s.connectOnLaunch = obj.value(u"connectOnLaunch"_s).toBool(false);
    s.simulationMode = obj.value(u"simulationMode"_s).toBool(false);
    s.useBitsPerSecond = obj.value(u"useBitsPerSecond"_s).toBool(false);
    s.lastProfileId = obj.value(u"lastProfileId"_s).toString();
    s.killSwitch = ipc::KillSwitchPolicy::fromJson(obj.value(u"killSwitch"_s).toObject());
    s.splitTunnel = ipc::SplitTunnelPolicy::fromJson(obj.value(u"splitTunnel"_s).toObject());
    return s;
}

QString AppSettings::defaultSettingsPath() {
    const QString cfgDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    return QDir(cfgDir.isEmpty() ? QDir::homePath() + u"/.config/lethe"_s : cfgDir)
        .filePath(u"settings.json"_s);
}

AppSettings AppSettings::load(const QString& path) {
    const QString target = path.isEmpty() ? defaultSettingsPath() : path;
    QFile f(target);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return {};
    }
    return fromJson(doc.object());
}

bool AppSettings::save(const QString& path) const {
    const QString target = path.isEmpty() ? defaultSettingsPath() : path;
    QFileInfo fi(target);
    QDir().mkpath(fi.absolutePath());

    QSaveFile f(target);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    const QByteArray payload = QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
    if (f.write(payload) != payload.size()) {
        f.cancelWriting();
        return false;
    }
    return f.commit();
}

} // namespace lethe::core
