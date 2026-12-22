#pragma once

#include "common/protocol/awg_config.h"

#include <QJsonObject>
#include <QString>

namespace lethe::core {

inline constexpr int kPingUnknown = -1;
inline constexpr int kPingUnreachable = -2;
inline constexpr int kPingInProgress = -3;

struct TunnelProfile {
    QString id;
    protocol::TunnelConfig config;
    QString group = QStringLiteral("Default");
    QString notes;
    bool favorite = false;
    bool failoverMember = false;
    int lastPingMs = kPingUnknown;
    qint64 createdAtMs = 0;
    qint64 lastUsedAtMs = 0;
    quint64 totalRxBytes = 0;
    quint64 totalTxBytes = 0;

    static TunnelProfile createNew(const protocol::TunnelConfig& cfg, const QString& group = QStringLiteral("Default"));

    QJsonObject toJson() const;
    static TunnelProfile fromJson(const QJsonObject& obj);
};

} // namespace lethe::core
