#include "client/core/models/profile.h"

#include <QDateTime>
#include <QUuid>

#include <algorithm>

namespace lethe::core {

using namespace Qt::StringLiterals;

TunnelProfile TunnelProfile::createNew(const protocol::TunnelConfig& cfg, const QString& group) {
    TunnelProfile p;
    p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    p.config = cfg;
    p.group = group.trimmed().isEmpty() ? u"Default"_s : group.trimmed();
    p.createdAtMs = QDateTime::currentMSecsSinceEpoch();
    return p;
}

QJsonObject TunnelProfile::toJson() const {
    return QJsonObject{
        {u"id"_s, id},
        {u"config"_s, config.toJson()},
        {u"group"_s, group},
        {u"notes"_s, notes},
        {u"favorite"_s, favorite},
        {u"failoverMember"_s, failoverMember},
        {u"lastPingMs"_s, lastPingMs == kPingInProgress ? kPingUnknown : lastPingMs},
        {u"createdAtMs"_s, createdAtMs},
        {u"lastUsedAtMs"_s, lastUsedAtMs},
        {u"totalRxBytes"_s, static_cast<qint64>(totalRxBytes)},
        {u"totalTxBytes"_s, static_cast<qint64>(totalTxBytes)},
    };
}

TunnelProfile TunnelProfile::fromJson(const QJsonObject& obj) {
    TunnelProfile p;
    p.id = obj.value(u"id"_s).toString();
    if (p.id.isEmpty()) {
        p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    p.config = protocol::TunnelConfig::fromJson(obj.value(u"config"_s).toObject());
    p.group = obj.value(u"group"_s).toString(u"Default"_s);
    p.notes = obj.value(u"notes"_s).toString();
    p.favorite = obj.value(u"favorite"_s).toBool(false);
    p.failoverMember = obj.value(u"failoverMember"_s).toBool(false);
    const int savedPing = obj.value(u"lastPingMs"_s).toInt(kPingUnknown);
    p.lastPingMs = (savedPing == kPingInProgress) ? kPingUnknown : savedPing;
    p.createdAtMs = obj.value(u"createdAtMs"_s).toInteger(0);
    p.lastUsedAtMs = obj.value(u"lastUsedAtMs"_s).toInteger(0);
    p.totalRxBytes = static_cast<quint64>(std::max<qint64>(0, obj.value(u"totalRxBytes"_s).toInteger(0)));
    p.totalTxBytes = static_cast<quint64>(std::max<qint64>(0, obj.value(u"totalTxBytes"_s).toInteger(0)));
    return p;
}

} // namespace lethe::core
