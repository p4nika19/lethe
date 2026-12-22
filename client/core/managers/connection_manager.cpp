#include "client/core/managers/connection_manager.h"

#include "common/logging/logger.h"

#include <QDateTime>
#include <QHostInfo>
#include <QPointer>

#include <algorithm>
#include <atomic>
#include <memory>

namespace lethe::core {

using namespace Qt::StringLiterals;

ConnectionManager::ConnectionManager(
    DaemonClient* daemonClient,
    ProfileManager* profileManager,
    AppSettings* settings,
    QObject* parent)
    : QObject(parent),
      m_daemon(daemonClient),
      m_profiles(profileManager),
      m_settings(settings) {
    m_history.reserve(kHistoryCapacity);

    connect(m_daemon, &DaemonClient::stateEventReceived, this, &ConnectionManager::onDaemonStateEvent);
    connect(m_daemon, &DaemonClient::telemetryEventReceived, this, &ConnectionManager::onDaemonTelemetryEvent);
    connect(m_daemon, &DaemonClient::connectionChanged, this, [this](bool connected) {
        if (!connected && m_snapshot.state != ipc::TunnelState::Disconnected) {
            m_snapshot = ipc::TelemetrySnapshot{};
            m_snapshot.state = ipc::TunnelState::Disconnected;
            emit telemetryChanged(m_snapshot);
        }
    });

    connect(&m_watchdogTimer, &QTimer::timeout, this, &ConnectionManager::onWatchdogTick);
    m_watchdogTimer.start(10'000);

    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &ConnectionManager::onReconnectTimer);
}

bool ConnectionManager::isConnectedOrBusy() const {
    return m_snapshot.state == ipc::TunnelState::Connecting
        || m_snapshot.state == ipc::TunnelState::Handshaking
        || m_snapshot.state == ipc::TunnelState::Connected
        || m_snapshot.state == ipc::TunnelState::Reconnecting;
}

void ConnectionManager::connectProfile(const QString& profileId) {
    auto profile = m_profiles->findById(profileId);
    if (!profile) {
        emit errorOccurred(u"Selected tunnel profile not found"_s);
        return;
    }

    const auto report = profile->config.validate();
    if (!report.valid) {
        emit errorOccurred(u"Configuration error: %1"_s.arg(report.errorMessages().first()));
        return;
    }

    m_reconnectTimer.stop();
    m_userRequestedDisconnect = false;
    m_targetProfileId = profileId;
    m_settings->lastProfileId = profileId;
    (void)m_settings->save();

    m_history.clear();
    m_peakRx = 0.0;
    m_peakTx = 0.0;
    m_lastRecordedRx = 0;
    m_lastRecordedTx = 0;
    emit trafficHistoryUpdated();

    // Resolve split-tunnel domains asynchronously if split tunneling is active (skip in simulation mode)
    const auto& domains = m_settings->splitTunnel.domains;
    if (!m_settings->simulationMode
        && m_settings->splitTunnel.mode != ipc::SplitTunnelMode::AllTraffic
        && !domains.isEmpty()) {
        auto remaining = std::make_shared<std::atomic<int>>(static_cast<int>(domains.size()));
        auto resolved = std::make_shared<QStringList>();
        const TunnelProfile capturedProfile = *profile;

        for (const QString& domain : domains) {
            QHostInfo::lookupHost(domain.trimmed(), this,
                [this, capturedProfile, remaining, resolved](const QHostInfo& info) {
                    if (info.error() == QHostInfo::NoError) {
                        for (const auto& addr : info.addresses()) {
                            if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
                                resolved->append(addr.toString() + u"/32"_s);
                            }
                        }
                    }
                    if (remaining->fetch_sub(1) == 1) {
                        if (m_userRequestedDisconnect || m_targetProfileId != capturedProfile.id) {
                            return;
                        }
                        resolved->removeDuplicates();
                        dispatchActivate(capturedProfile, *resolved);
                    }
                });
        }
        return;
    }

    dispatchActivate(*profile, {});
}

void ConnectionManager::dispatchActivate(
    const TunnelProfile& profile,
    const QStringList& resolvedDomainIps) {
    if (!m_daemon->isConnected()) {
        emit errorOccurred(u"Daemon IPC channel is not connected"_s);
        return;
    }

    ipc::ActivateRequest req;
    req.profileId = profile.id;
    req.interfaceName = m_settings->interfaceName;
    req.config = profile.config;
    req.splitTunnel = m_settings->splitTunnel;
    req.splitTunnel.resolvedDomainIps = resolvedDomainIps;
    req.killSwitch = m_settings->killSwitch;
    req.simulateBackend = m_settings->simulationMode;

    log::info(u"Core"_s, u"Activating tunnel '%1' (%2, simulate=%3)"_s
                             .arg(profile.config.name,
                                  protocol::versionToTag(profile.config.detectVersion()),
                                  req.simulateBackend ? u"on"_s : u"off"_s));

    m_daemon->sendCommandAsync(u"activate"_s, req.toJson(),
        [this](std::expected<QJsonObject, QString> reply) {
            if (!reply) {
                log::error(u"Core"_s, u"Tunnel activation failed: %1"_s.arg(reply.error()));
                emit errorOccurred(reply.error());
                return;
            }
            m_snapshot = ipc::TelemetrySnapshot::fromJson(*reply);
            emit telemetryChanged(m_snapshot);
        });
}

void ConnectionManager::disconnectTunnel() {
    m_userRequestedDisconnect = true;
    m_reconnectTimer.stop();
    m_reconnectAttempts = 0;

    if (!m_daemon->isConnected()) {
        m_snapshot = ipc::TelemetrySnapshot{};
        emit telemetryChanged(m_snapshot);
        return;
    }

    m_daemon->sendCommandAsync(u"deactivate"_s, {},
        [this](std::expected<QJsonObject, QString> reply) {
            if (!reply) {
                emit errorOccurred(reply.error());
                return;
            }
            m_snapshot = ipc::TelemetrySnapshot::fromJson(*reply);
            emit telemetryChanged(m_snapshot);
        });
}

void ConnectionManager::toggleConnection(const QString& profileId) {
    if (isConnectedOrBusy()) {
        if (!profileId.isEmpty() && profileId != m_snapshot.activeProfileId) {
            connectProfile(profileId);
        } else {
            disconnectTunnel();
        }
    } else {
        connectProfile(profileId);
    }
}

void ConnectionManager::syncKillSwitch() {
    if (!m_daemon->isConnected()) {
        return;
    }
    m_daemon->sendCommandAsync(u"set_killswitch"_s, m_settings->killSwitch.toJson(),
        [this](std::expected<QJsonObject, QString> reply) {
            if (!reply) {
                log::warning(u"Firewall"_s, u"Kill switch sync failed: %1"_s.arg(reply.error()));
                emit errorOccurred(reply.error());
                return;
            }
            m_snapshot = ipc::TelemetrySnapshot::fromJson(*reply);
            emit telemetryChanged(m_snapshot);
        });
}

void ConnectionManager::syncSplitTunnel() {
    if (!m_daemon->isConnected() || !isConnectedOrBusy()) {
        return;
    }

    auto sendPolicy = [this](const QStringList& resolvedIps) {
        if (!m_daemon->isConnected() || !isConnectedOrBusy()) {
            return;
        }
        ipc::SplitTunnelPolicy policy = m_settings->splitTunnel;
        policy.resolvedDomainIps = resolvedIps;
        m_daemon->sendCommandAsync(u"update_split_tunnel"_s, policy.toJson(),
            [this](std::expected<QJsonObject, QString> reply) {
                if (!reply) {
                    log::warning(u"SplitApp"_s, u"Split tunnel live sync warning: %1"_s.arg(reply.error()));
                    emit errorOccurred(reply.error());
                }
            });
    };

    const auto& domains = m_settings->splitTunnel.domains;
    if (m_settings->splitTunnel.mode != ipc::SplitTunnelMode::AllTraffic && !domains.isEmpty()) {
        auto remaining = std::make_shared<std::atomic<int>>(static_cast<int>(domains.size()));
        auto resolved = std::make_shared<QStringList>();
        QPointer<ConnectionManager> guard(this);
        for (const QString& domain : domains) {
            QHostInfo::lookupHost(domain.trimmed(), this,
                [guard, remaining, resolved, sendPolicy](const QHostInfo& info) {
                    if (info.error() == QHostInfo::NoError) {
                        for (const auto& addr : info.addresses()) {
                            if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
                                resolved->append(addr.toString() + u"/32"_s);
                            }
                        }
                    }
                    if (remaining->fetch_sub(1) == 1 && guard) {
                        resolved->removeDuplicates();
                        sendPolicy(*resolved);
                    }
                });
        }
        return;
    }

    sendPolicy({});
}

void ConnectionManager::refreshStatus() {
    if (!m_daemon->isConnected()) {
        return;
    }
    m_daemon->sendCommandAsync(u"status"_s, {},
        [this](std::expected<QJsonObject, QString> reply) {
            if (reply) {
                m_snapshot = ipc::TelemetrySnapshot::fromJson(*reply);
                if (!m_snapshot.activeProfileId.isEmpty() && m_targetProfileId.isEmpty()) {
                    m_targetProfileId = m_snapshot.activeProfileId;
                }
                emit telemetryChanged(m_snapshot);
            }
        });
}

void ConnectionManager::onDaemonStateEvent(const ipc::TelemetrySnapshot& snap) {
    m_snapshot = snap;

    if (snap.state == ipc::TunnelState::Connected) {
        m_reconnectAttempts = 0;
        m_reconnectTimer.stop();
    } else if (snap.state == ipc::TunnelState::Error && !m_userRequestedDisconnect) {
        if (!snap.lastError.isEmpty()) {
            emit errorOccurred(snap.lastError);
        }
        scheduleReconnectOrFailover();
    }

    emit telemetryChanged(m_snapshot);
}

void ConnectionManager::onDaemonTelemetryEvent(const ipc::TelemetrySnapshot& snap) {
    m_snapshot = snap;

    if (snap.state == ipc::TunnelState::Connected) {
        if (m_history.size() >= kHistoryCapacity) {
            m_history.removeFirst();
        }
        m_history.append({
            QDateTime::currentMSecsSinceEpoch(),
            snap.rxBytesPerSec,
            snap.txBytesPerSec,
        });
        m_peakRx = std::max(m_peakRx, snap.rxBytesPerSec);
        m_peakTx = std::max(m_peakTx, snap.txBytesPerSec);

        if (snap.rxBytes >= m_lastRecordedRx && snap.txBytes >= m_lastRecordedTx) {
            const quint64 dRx = snap.rxBytes - m_lastRecordedRx;
            const quint64 dTx = snap.txBytes - m_lastRecordedTx;
            if ((dRx > 0 || dTx > 0) && !snap.activeProfileId.isEmpty()) {
                m_profiles->recordTransfer(snap.activeProfileId, dRx, dTx);
            }
        }
        m_lastRecordedRx = snap.rxBytes;
        m_lastRecordedTx = snap.txBytes;
        emit trafficHistoryUpdated();
    }

    emit telemetryChanged(m_snapshot);
}

void ConnectionManager::onWatchdogTick() {
    if (!m_settings->handshakeWatchdog || m_snapshot.state != ipc::TunnelState::Connected) {
        return;
    }
    if (m_settings->simulationMode || m_snapshot.lastHandshakeMs <= 0) {
        return;
    }
    const qint64 ageSec = (QDateTime::currentMSecsSinceEpoch() - m_snapshot.lastHandshakeMs) / 1000LL;
    if (ageSec > m_settings->handshakeStaleSec) {
        log::warning(u"Watchdog"_s,
                     u"Handshake stale (%1s > %2s); triggering reconnect"_s
                         .arg(ageSec)
                         .arg(m_settings->handshakeStaleSec));
        scheduleReconnectOrFailover();
    }
}

QString ConnectionManager::pickFailoverProfileId(const QString& failedId) const {
    if (!m_settings->failoverEnabled) {
        return failedId;
    }
    const auto& list = m_profiles->profiles();
    QStringList candidates;
    for (const auto& p : list) {
        if (p.failoverMember && p.id != failedId) {
            candidates.append(p.id);
        }
    }
    if (candidates.isEmpty()) {
        for (const auto& p : list) {
            if (p.favorite && p.id != failedId) {
                candidates.append(p.id);
            }
        }
    }
    return candidates.isEmpty() ? failedId : candidates.first();
}

void ConnectionManager::scheduleReconnectOrFailover() {
    if (!m_settings->autoReconnect || m_targetProfileId.isEmpty() || m_userRequestedDisconnect) {
        return;
    }
    ++m_reconnectAttempts;
    if (m_reconnectAttempts >= 3 && m_settings->failoverEnabled) {
        const QString nextId = pickFailoverProfileId(m_targetProfileId);
        if (nextId != m_targetProfileId) {
            log::info(u"Failover"_s, u"Switching to failover profile %1"_s.arg(nextId));
            m_targetProfileId = nextId;
            m_reconnectAttempts = 1;
        }
    }

    const int delaySec = std::min(15, 2 * m_reconnectAttempts);
    m_snapshot.state = ipc::TunnelState::Reconnecting;
    emit telemetryChanged(m_snapshot);
    log::info(u"Reconnect"_s, u"Retry #%1 scheduled in %2s"_s.arg(m_reconnectAttempts).arg(delaySec));
    m_reconnectTimer.start(delaySec * 1000);
}

void ConnectionManager::onReconnectTimer() {
    if (!m_userRequestedDisconnect && !m_targetProfileId.isEmpty()) {
        connectProfile(m_targetProfileId);
    }
}

} // namespace lethe::core
