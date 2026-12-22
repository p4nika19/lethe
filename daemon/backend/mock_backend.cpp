#include "daemon/backend/mock_backend.h"

#include "common/crypto/keys.h"
#include "common/logging/logger.h"

#include <QDateTime>

#include <cmath>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

QString MockTunnelBackend::name() const {
    return u"simulation"_s;
}

bool MockTunnelBackend::isActive() const {
    return m_active;
}

std::expected<void, QString> MockTunnelBackend::up(
    const QString& ifName,
    const protocol::TunnelConfig& config,
    const QString& resolvedEndpointIp,
    const QStringList& allowedIps) {
    // Validate UAPI serialization even in simulation mode so protocol bugs surface immediately
    auto ifaceCheck = protocol::serializeUapiInterface(config, true);
    if (!ifaceCheck) {
        return std::unexpected(ifaceCheck.error());
    }
    auto peerCheck = protocol::serializeUapiPeer(config, resolvedEndpointIp, allowedIps);
    if (!peerCheck) {
        return std::unexpected(peerCheck.error());
    }

    m_active = true;
    m_ifName = ifName;
    m_peerPubKey = config.peer.publicKey;
    m_endpoint = u"%1:%2"_s.arg(
        resolvedEndpointIp.isEmpty() ? config.peer.endpointHost : resolvedEndpointIp)
                     .arg(config.peer.endpointPort);
    m_allowedIps = allowedIps.isEmpty() ? config.peer.allowedIps : allowedIps;
    m_rxBytes = 0;
    m_txBytes = 0;
    m_tick = 0;
    m_startedEpochMs = QDateTime::currentMSecsSinceEpoch();
    m_elapsed.start();

    log::info(u"Simulation"_s, u"Virtual AWG interface %1 online (%2)"_s.arg(
        ifName, protocol::versionToDisplay(config.detectVersion())));
    return {};
}

std::expected<void, QString> MockTunnelBackend::down(const QString& ifName) {
    if (m_active) {
        log::info(u"Simulation"_s, u"Virtual AWG interface %1 brought down"_s.arg(
            ifName.isEmpty() ? m_ifName : ifName));
    }
    m_active = false;
    m_ifName.clear();
    return {};
}

std::expected<protocol::UapiDeviceStatus, QString> MockTunnelBackend::queryStatus(
    const QString& /*ifName*/) {
    if (!m_active) {
        return std::unexpected(u"Simulated tunnel is inactive"_s);
    }

    protocol::UapiDeviceStatus status;
    status.errCode = 0;
    status.listenPort = 51820;

    protocol::UapiPeerStatus peer;
    peer.publicKeyB64 = m_peerPubKey;
    peer.endpoint = m_endpoint;
    peer.allowedIps = m_allowedIps;

    // Simulate realistic handshake completion after ~150 ms
    if (m_elapsed.elapsed() >= 150) {
        ++m_tick;
        const double wave = 0.55 + 0.45 * std::sin(static_cast<double>(m_tick) * 0.35);
        const quint64 rxDelta = static_cast<quint64>(48'000.0 * wave) + crypto::randomRange(8'000, 95'000);
        const quint64 txDelta = static_cast<quint64>(14'000.0 * wave) + crypto::randomRange(2'500, 28'000);
        m_rxBytes += rxDelta;
        m_txBytes += txDelta;
        peer.lastHandshakeMs = m_startedEpochMs + 150;
    }

    peer.rxBytes = m_rxBytes;
    peer.txBytes = m_txBytes;
    status.peers.append(peer);
    return status;
}

} // namespace lethe::daemon
