#pragma once

#include "daemon/backend/tunnel_backend.h"

#include <QProcess>

#include <memory>

namespace lethe::daemon {

class AmneziaWgGoBackend final : public ITunnelBackend {
public:
    AmneziaWgGoBackend();
    ~AmneziaWgGoBackend() override;

    static QString locateBinary();
    static bool isKernelModuleLoaded();
    static QString uapiSocketPath(const QString& ifName);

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
    static std::expected<QByteArray, QString> sendUapi(
        const QString& socketPath,
        const QByteArray& payload,
        int timeoutMs = 3000);

    static bool waitForSocket(const QString& socketPath, QProcess* proc, int timeoutMs = 5000);

    std::unique_ptr<QProcess> m_process;
    QString m_activeIfName;
    QString m_activePeerPubKey;
};

} // namespace lethe::daemon
