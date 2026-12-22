#pragma once

#include "common/protocol/awg_config.h"

#include <QString>
#include <QStringList>

#include <expected>

namespace lethe::daemon {

class ITunnelBackend {
public:
    virtual ~ITunnelBackend() = default;

    virtual QString name() const = 0;
    virtual bool isActive() const = 0;

    virtual std::expected<void, QString> up(
        const QString& ifName,
        const protocol::TunnelConfig& config,
        const QString& resolvedEndpointIp,
        const QStringList& allowedIps) = 0;

    virtual std::expected<void, QString> down(const QString& ifName) = 0;

    virtual std::expected<protocol::UapiDeviceStatus, QString> queryStatus(
        const QString& ifName) = 0;
};

} // namespace lethe::daemon
