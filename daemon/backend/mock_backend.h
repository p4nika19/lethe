#pragma once

#include "daemon/backend/tunnel_backend.h"

#include <QElapsedTimer>

#include <cstdint>

namespace lethe::daemon {

class MockTunnelBackend final : public ITunnelBackend {
public:
    MockTunnelBackend() = default;
    ~MockTunnelBackend() override = default;

    QString name() const override;
    bool isActive() const override;

    std::expected<void, QString> up(
        const QString& ifName,
        const protocol::TunnelConfig& config,
        const QString& resolvedEndpointIp,
        const QStringList& allowedIps) override;

    std::expected<void, QString> down(const QString& ifName) override;

    std::expected<protocol::UapiDeviceStatus, QString> queryStatus(
        const QString& ifName) override;

private:
    bool m_active = false;
    QString m_ifName;
    QString m_peerPubKey;
    QString m_endpoint;
    QStringList m_allowedIps;
    QElapsedTimer m_elapsed;
    qint64 m_startedEpochMs = 0;
    quint64 m_rxBytes = 0;
    quint64 m_txBytes = 0;
    uint32_t m_tick = 0;
};

} // namespace lethe::daemon
