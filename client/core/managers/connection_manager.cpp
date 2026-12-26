#include "client/core/managers/connection_manager.h"

#include "common/crypto/keys.h"
#include "common/logging/logger.h"

#include <QDateTime>
#include <QHostAddress>
#include <QHostInfo>
#include <QPointer>

#include <algorithm>
#include <memory>
#include <tuple>
#include <utility>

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
        if (!connected) {
            m_profiles->flushTransferStats();
            m_clientReconnecting = false;
            m_reconnectTimer.stop();
            ++m_connectGen;
            ++m_splitSyncGen;
            if (m_snapshot.state != ipc::TunnelState::Disconnected) {
                ipc::TelemetrySnapshot disc;
                disc.state = ipc::TunnelState::Disconnected;
                applySnapshot(disc);
            }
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

void ConnectionManager::applySnapshot(const ipc::TelemetrySnapshot& snap) {
    const bool stateOrMetaChanged =
        m_snapshot.state != snap.state
        || m_snapshot.activeProfileId != snap.activeProfileId
        || m_snapshot.activeProfileName != snap.activeProfileName
        || m_snapshot.backendName != snap.backendName
        || m_snapshot.interfaceName != snap.interfaceName
        || m_snapshot.killSwitchArmed != snap.killSwitchArmed
        || m_snapshot.lastError != snap.lastError;

    const auto prevState = m_snapshot.state;
    m_snapshot = snap;

    if (snap.state == ipc::TunnelState::Handshaking) {
        if (prevState != ipc::TunnelState::Handshaking) {
            m_handshakingSinceMs = QDateTime::currentMSecsSinceEpoch();
        }
    } else {
        m_handshakingSinceMs = 0;
    }

    if (prevState == ipc::TunnelState::Connected && snap.state != ipc::TunnelState::Connected) {
        m_profiles->flushTransferStats();
    }

    if (stateOrMetaChanged) {
        emit connectionStateChanged(m_snapshot);
    }
    emit telemetryChanged(m_snapshot);
}

void ConnectionManager::emitErrorOnce(const QString& message) {
    if (message.isEmpty()) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (message == m_lastEmittedError && (now - m_lastEmittedErrorMs) < 3000LL) {
        return;
    }
    m_lastEmittedError = message;
    m_lastEmittedErrorMs = now;
    emit errorOccurred(message);
}

void ConnectionManager::resolveSplitDomainsAsync(
    const QStringList& domains,
    int timeoutMs,
    std::function<void(QStringList)> callback) {
    QStringList uniqueDomains;
    uniqueDomains.reserve(domains.size());
    for (const QString& raw : domains) {
        const QString trimmed = raw.trimmed();
        if (!trimmed.isEmpty() && !uniqueDomains.contains(trimmed, Qt::CaseInsensitive)) {
            uniqueDomains.append(trimmed);
        }
    }

    if (uniqueDomains.isEmpty()) {
        if (callback) {
            callback({});
        }
        return;
    }

    struct ResolveState {
        int remaining = 0;
        bool completed = false;
        QStringList resolved;
        QPointer<QTimer> timer;
        std::function<void(QStringList)> callback;
    };

    auto state = std::make_shared<ResolveState>();
    state->remaining = static_cast<int>(uniqueDomains.size());
    state->callback = std::move(callback);

    auto finish = [state] {
        if (state->completed) {
            return;
        }
        state->completed = true;
        if (state->timer) {
            state->timer->stop();
            state->timer->deleteLater();
            state->timer = nullptr;
        }
        state->resolved.removeDuplicates();
        auto cb = std::move(state->callback);
        if (cb) {
            cb(std::move(state->resolved));
        }
    };

    auto* timer = new QTimer(this);
    timer->setSingleShot(true);
    state->timer = timer;
    connect(timer, &QTimer::timeout, this, [finish] { finish(); });
    timer->start(timeoutMs);

    for (const QString& domain : uniqueDomains) {
        QHostInfo::lookupHost(domain, this, [state, finish](const QHostInfo& info) {
            if (state->completed) {
                return;
            }
            if (info.error() == QHostInfo::NoError) {
                for (const auto& addr : info.addresses()) {
                    if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
                        state->resolved.append(addr.toString() + u"/32"_s);
                    } else if (addr.protocol() == QAbstractSocket::IPv6Protocol) {
                        state->resolved.append(addr.toString() + u"/128"_s);
                    }
                }
            }
            if (--state->remaining <= 0) {
                finish();
            }
        });
    }
}

void ConnectionManager::connectProfile(const QString& profileId) {
    m_failedFailoverIds.clear();
    m_reconnectAttempts = 0;
    m_lastEmittedError.clear();
    m_userRequestedDisconnect = false;
    m_clientReconnecting = false;
    startConnect(profileId, false);
}

void ConnectionManager::startConnect(const QString& profileId, bool fromReconnect) {
    const TunnelProfile* profile = m_profiles->findPtrById(profileId);
    if (!profile) {
        emitErrorOnce(u"Selected tunnel profile not found"_s);
        return;
    }

    const auto report = profile->config.validate();
    if (!report.valid) {
        emitErrorOnce(u"Configuration error: %1"_s.arg(report.errorMessages().first()));
        return;
    }

    m_reconnectTimer.stop();
    m_clientReconnecting = false;
    m_userRequestedDisconnect = false;
    m_targetProfileId = profileId;
    const quint64 gen = ++m_connectGen;

    if (!fromReconnect || m_settings->lastProfileId != profileId) {
        m_settings->lastProfileId = profileId;
        (void)m_settings->save();
    }

    m_history.clear();
    m_peakRx = 0.0;
    m_peakTx = 0.0;
    m_lastRecordedRx = 0;
    m_lastRecordedTx = 0;
    emit trafficHistoryUpdated();

    ipc::TelemetrySnapshot connectingSnap;
    connectingSnap.state = ipc::TunnelState::Connecting;
    connectingSnap.activeProfileId = profile->id;
    connectingSnap.activeProfileName = profile->config.name;
    connectingSnap.interfaceName = m_settings->interfaceName;
    connectingSnap.killSwitchArmed = m_snapshot.killSwitchArmed;
    applySnapshot(connectingSnap);

    // Resolve split-tunnel domains asynchronously when active (skip in simulation or strict kill switch)
    const bool strictKillSwitchBlocking = m_settings->killSwitch.enabled && m_settings->killSwitch.strictMode;
    const auto& domains = m_settings->splitTunnel.domains;
    if (!m_settings->simulationMode
        && !strictKillSwitchBlocking
        && m_settings->splitTunnel.mode != ipc::SplitTunnelMode::AllTraffic
        && !domains.isEmpty()) {
        QPointer<ConnectionManager> guard(this);
        TunnelProfile captured = *profile;
        resolveSplitDomainsAsync(
            domains, 2500,
            [guard, gen, captured = std::move(captured)](const QStringList& resolvedIps) {
                if (!guard || guard->m_connectGen != gen || guard->m_userRequestedDisconnect) {
                    return;
                }
                guard->dispatchActivate(captured, resolvedIps);
            });
        return;
    }

    dispatchActivate(*profile, {});
}

void ConnectionManager::dispatchActivate(
    const TunnelProfile& profile,
    const QStringList& resolvedDomainIps) {
    if (!m_daemon->isConnected()) {
        ipc::TelemetrySnapshot errSnap = m_snapshot;
        errSnap.state = ipc::TunnelState::Error;
        errSnap.lastError = u"Daemon IPC channel is not connected"_s;
        applySnapshot(errSnap);
        emitErrorOnce(errSnap.lastError);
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

    QPointer<ConnectionManager> guard(this);
    const quint64 gen = m_connectGen;
    m_daemon->sendCommandAsync(u"activate"_s, req.toJson(),
        [guard, gen](std::expected<QJsonObject, QString> reply) {
            if (!guard || guard->m_connectGen != gen) {
                return;
            }
            if (!reply) {
                log::error(u"Core"_s, u"Tunnel activation failed: %1"_s.arg(reply.error()));
                if (guard->m_snapshot.state == ipc::TunnelState::Connecting) {
                    ipc::TelemetrySnapshot errSnap = guard->m_snapshot;
                    errSnap.state = ipc::TunnelState::Error;
                    errSnap.lastError = reply.error();
                    guard->applySnapshot(errSnap);
                }
                guard->emitErrorOnce(reply.error());
                return;
            }
            guard->applySnapshot(ipc::TelemetrySnapshot::fromJson(*reply));
        });
}

void ConnectionManager::disconnectTunnel() {
    m_userRequestedDisconnect = true;
    m_clientReconnecting = false;
    m_reconnectTimer.stop();
    m_reconnectAttempts = 0;
    m_failedFailoverIds.clear();
    m_lastEmittedError.clear();
    ++m_connectGen;
    ++m_splitSyncGen;
    m_profiles->flushTransferStats();

    if (!m_daemon->isConnected()) {
        applySnapshot(ipc::TelemetrySnapshot{});
        return;
    }

    QPointer<ConnectionManager> guard(this);
    m_daemon->sendCommandAsync(u"deactivate"_s, {},
        [guard](std::expected<QJsonObject, QString> reply) {
            if (!guard) {
                return;
            }
            if (!reply) {
                guard->emitErrorOnce(reply.error());
                guard->refreshStatus();
                return;
            }
            guard->applySnapshot(ipc::TelemetrySnapshot::fromJson(*reply));
        });
}

void ConnectionManager::toggleConnection(const QString& profileId) {
    if (m_snapshot.state == ipc::TunnelState::Disconnecting) {
        return;
    }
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
    QPointer<ConnectionManager> guard(this);
    m_daemon->sendCommandAsync(u"set_killswitch"_s, m_settings->killSwitch.toJson(),
        [guard](std::expected<QJsonObject, QString> reply) {
            if (!guard) {
                return;
            }
            if (!reply) {
                log::warning(u"Firewall"_s, u"Kill switch sync failed: %1"_s.arg(reply.error()));
                guard->emitErrorOnce(reply.error());
                return;
            }
            guard->applySnapshot(ipc::TelemetrySnapshot::fromJson(*reply));
        });
}

void ConnectionManager::syncSplitTunnel() {
    if (!m_daemon->isConnected() || !isConnectedOrBusy()) {
        return;
    }

    const quint64 gen = ++m_splitSyncGen;
    const ipc::SplitTunnelPolicy policySnapshot = m_settings->splitTunnel;

    auto sendPolicy = [this, gen](ipc::SplitTunnelPolicy policy, QStringList resolvedIps) {
        if (m_splitSyncGen != gen || !m_daemon->isConnected() || !isConnectedOrBusy()) {
            return;
        }
        policy.resolvedDomainIps = std::move(resolvedIps);
        QPointer<ConnectionManager> guard(this);
        m_daemon->sendCommandAsync(u"update_split_tunnel"_s, policy.toJson(),
            [guard](std::expected<QJsonObject, QString> reply) {
                if (!guard) {
                    return;
                }
                if (!reply) {
                    log::warning(u"SplitApp"_s, u"Split tunnel live sync warning: %1"_s.arg(reply.error()));
                    guard->emitErrorOnce(reply.error());
                }
            });
    };

    if (policySnapshot.mode != ipc::SplitTunnelMode::AllTraffic && !policySnapshot.domains.isEmpty()) {
        QPointer<ConnectionManager> guard(this);
        resolveSplitDomainsAsync(
            policySnapshot.domains, 2500,
            [guard, gen, policySnapshot, sendPolicy](QStringList resolvedIps) {
                if (!guard || guard->m_splitSyncGen != gen) {
                    return;
                }
                sendPolicy(policySnapshot, std::move(resolvedIps));
            });
        return;
    }

    sendPolicy(policySnapshot, {});
}

void ConnectionManager::refreshStatus() {
    if (!m_daemon->isConnected()) {
        return;
    }
    QPointer<ConnectionManager> guard(this);
    m_daemon->sendCommandAsync(u"status"_s, {},
        [guard](std::expected<QJsonObject, QString> reply) {
            if (!guard || !reply) {
                return;
            }
            const auto snap = ipc::TelemetrySnapshot::fromJson(*reply);
            if (snap.state == ipc::TunnelState::Connected) {
                guard->m_lastRecordedRx = snap.rxBytes;
                guard->m_lastRecordedTx = snap.txBytes;
            }
            if (!snap.activeProfileId.isEmpty() && guard->m_targetProfileId.isEmpty()) {
                guard->m_targetProfileId = snap.activeProfileId;
            }
            guard->applySnapshot(snap);
        });
}

void ConnectionManager::onDaemonStateEvent(const ipc::TelemetrySnapshot& snap) {
    if (m_clientReconnecting && m_reconnectTimer.isActive()) {
        if (snap.state == ipc::TunnelState::Disconnected
            || snap.state == ipc::TunnelState::Disconnecting
            || snap.state == ipc::TunnelState::Connected) {
            return;
        }
    }

    if (snap.state == ipc::TunnelState::Connected) {
        m_clientReconnecting = false;
        m_reconnectAttempts = 0;
        m_reconnectTimer.stop();
        m_failedFailoverIds.clear();
        m_lastEmittedError.clear();
        applySnapshot(snap);

        if (!m_settings->simulationMode
            && m_settings->killSwitch.enabled
            && m_settings->killSwitch.strictMode
            && m_settings->splitTunnel.mode != ipc::SplitTunnelMode::AllTraffic
            && !m_settings->splitTunnel.domains.isEmpty()) {
            syncSplitTunnel();
        }
        return;
    }

    if (snap.state == ipc::TunnelState::Error && !m_userRequestedDisconnect) {
        applySnapshot(snap);
        if (!snap.lastError.isEmpty()) {
            emitErrorOnce(snap.lastError);
        }
        scheduleReconnectOrFailover();
        return;
    }

    applySnapshot(snap);
}

void ConnectionManager::onDaemonTelemetryEvent(const ipc::TelemetrySnapshot& snap) {
    if (m_clientReconnecting || m_reconnectTimer.isActive()) {
        return;
    }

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

    applySnapshot(snap);
}

void ConnectionManager::onWatchdogTick() {
    if (m_reconnectTimer.isActive() || !m_settings->autoReconnect) {
        return;
    }
    if (!m_settings->handshakeWatchdog || m_settings->simulationMode) {
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    if (m_snapshot.state == ipc::TunnelState::Handshaking) {
        if (m_handshakingSinceMs > 0 && (nowMs - m_handshakingSinceMs) > 30'000LL) {
            log::warning(u"Watchdog"_s,
                         u"Handshake stalled (>30s in Handshaking state); triggering reconnect"_s);
            m_handshakingSinceMs = 0;
            triggerWatchdogReconnect();
        }
        return;
    }

    if (m_snapshot.state != ipc::TunnelState::Connected || m_snapshot.lastHandshakeMs <= 0) {
        return;
    }

    const qint64 ageSec = (nowMs - m_snapshot.lastHandshakeMs) / 1000LL;
    if (ageSec > m_settings->handshakeStaleSec) {
        log::warning(u"Watchdog"_s,
                     u"Handshake stale (%1s > %2s); triggering reconnect"_s
                         .arg(ageSec)
                         .arg(m_settings->handshakeStaleSec));
        triggerWatchdogReconnect();
    }
}

void ConnectionManager::triggerWatchdogReconnect() {
    if (!m_settings->autoReconnect || m_targetProfileId.isEmpty() || m_userRequestedDisconnect) {
        return;
    }
    m_clientReconnecting = true;
    ++m_connectGen;
    ++m_splitSyncGen;
    m_profiles->flushTransferStats();

    if (m_daemon->isConnected()) {
        QPointer<ConnectionManager> guard(this);
        m_daemon->sendCommandAsync(u"deactivate"_s, {},
            [guard](std::expected<QJsonObject, QString> reply) {
                if (guard && !reply) {
                    log::warning(u"Watchdog"_s, u"Stale tunnel deactivate warning: %1"_s.arg(reply.error()));
                }
            });
    }

    scheduleReconnectOrFailover();
}

QString ConnectionManager::pickFailoverProfileId(const QString& failedId) const {
    if (!m_settings->failoverEnabled) {
        return failedId;
    }
    const auto& list = m_profiles->profiles();
    auto collect = [&](bool useFailoverFlag) {
        QStringList untried;
        QStringList allOther;
        for (const auto& p : list) {
            const bool eligible = useFailoverFlag ? p.failoverMember : p.favorite;
            if (!eligible || p.id == failedId) {
                continue;
            }
            allOther.append(p.id);
            if (!m_failedFailoverIds.contains(p.id)) {
                untried.append(p.id);
            }
        }
        return std::pair{std::move(untried), std::move(allOther)};
    };

    auto [untried, allOther] = collect(true);
    if (allOther.isEmpty()) {
        std::tie(untried, allOther) = collect(false);
    }
    if (!untried.isEmpty()) {
        return untried.first();
    }
    return allOther.isEmpty() ? failedId : allOther.first();
}

void ConnectionManager::scheduleReconnectOrFailover() {
    if (!m_settings->autoReconnect || m_targetProfileId.isEmpty() || m_userRequestedDisconnect) {
        return;
    }
    ++m_reconnectAttempts;
    if (m_reconnectAttempts >= 3 && m_settings->failoverEnabled) {
        m_failedFailoverIds.insert(m_targetProfileId);
        const QString nextId = pickFailoverProfileId(m_targetProfileId);
        if (m_failedFailoverIds.contains(nextId) && nextId != m_targetProfileId) {
            m_failedFailoverIds.clear();
            m_failedFailoverIds.insert(m_targetProfileId);
        }
        if (nextId != m_targetProfileId) {
            log::info(u"Failover"_s, u"Switching to failover profile %1"_s.arg(nextId));
            m_targetProfileId = nextId;
            m_reconnectAttempts = 1;
        }
    }

    const int shift = std::min(std::max(m_reconnectAttempts - 1, 0), 5);
    const int baseDelay = std::min(60, static_cast<int>(2U << static_cast<unsigned int>(shift)));
    const int jitter = static_cast<int>(crypto::randomRange(0, 2));
    const int delaySec = baseDelay + jitter;

    m_clientReconnecting = true;
    ipc::TelemetrySnapshot reconSnap = m_snapshot;
    reconSnap.state = ipc::TunnelState::Reconnecting;
    applySnapshot(reconSnap);
    log::info(u"Reconnect"_s, u"Retry #%1 scheduled in %2s"_s.arg(m_reconnectAttempts).arg(delaySec));
    m_reconnectTimer.start(delaySec * 1000);
}

void ConnectionManager::onReconnectTimer() {
    if (m_userRequestedDisconnect || m_targetProfileId.isEmpty()) {
        m_clientReconnecting = false;
        return;
    }

    const TunnelProfile* profile = m_profiles->findPtrById(m_targetProfileId);
    const bool valid = profile && profile->config.validate().valid;
    if (!valid) {
        if (m_settings->failoverEnabled) {
            m_failedFailoverIds.insert(m_targetProfileId);
            const QString nextId = pickFailoverProfileId(m_targetProfileId);
            if (nextId != m_targetProfileId && !m_failedFailoverIds.contains(nextId)) {
                log::warning(u"Failover"_s,
                             u"Profile unavailable/invalid during reconnect; advancing to %1"_s.arg(nextId));
                m_targetProfileId = nextId;
                m_reconnectAttempts = 1;
                startConnect(m_targetProfileId, true);
                return;
            }
        }
        m_clientReconnecting = false;
        ipc::TelemetrySnapshot errSnap = m_snapshot;
        errSnap.state = ipc::TunnelState::Error;
        errSnap.lastError = !profile
            ? u"Reconnect aborted: target profile no longer exists"_s
            : u"Reconnect aborted: target profile configuration is invalid"_s;
        applySnapshot(errSnap);
        emitErrorOnce(errSnap.lastError);
        return;
    }

    startConnect(m_targetProfileId, true);
}

} // namespace lethe::core
