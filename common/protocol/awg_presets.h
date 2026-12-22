#pragma once

#include "common/protocol/awg_config.h"

#include <QList>
#include <QString>

namespace lethe::protocol {

struct ObfuscationPreset {
    QString id;
    QString name;
    QString summary;
    ProtocolVersion version = ProtocolVersion::Awg31;
    int recommendedMtu = 1376;
    QString keepalive = QStringLiteral("25-35");
    ObfuscationParams params;
};

QList<ObfuscationPreset> builtinPresets();
ObfuscationParams generateRandomizedParams(ProtocolVersion version);

} // namespace lethe::protocol
