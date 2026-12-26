#include "daemon/core/tunnel_daemon.h"

#include "common/crypto/keys.h"
#include "common/logging/logger.h"
#include "common/network/cidr.h"
#include "daemon/backend/amneziawg_go_backend.h"
#include "daemon/backend/mock_backend.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QHostInfo>

#include <net/if.h>
#include <unistd.h>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

TunnelDaemon::TunnelDaemon(QObject* parent) : QObject(parent) {
    connect(&m_pollTimer, &QTimer::timeout, this, &TunnelDaemon::pollBackend);
}

TunnelDaemon::~TunnelDaemon() {
    if (m_backend || m_snapshot.state != ipc::TunnelState::Disconnected || m_activeIfIndex > 0) {
        if (auto res = deactivate(); !res) {
            log::warning(u"Daemon"_s, u"Destructor deactivate warning: %1"_s.arg(res.error()));
        }
    }
    wipeStoredSecrets();
}

void TunnelDaemon::recoverFromPreviousCrash() {
    if (::geteuid() != 0) {
        return;
    }
    log::info(u"Daemon"_s, u"Running idempotent startup crash-recovery check"_s);
    DnsManager::recoverStaleBackup();
    ProcessBypassManager::recoverStaleCgroup();
    m_routes.cleanupStaleLetheRouting();
    if (auto res = FirewallManager::cleanupStaleTables(false); !res) {
        log::warning(u"Firewall"_s, u"Startup nftables cleanup warning: %1"_s.arg(res.error()));
    }
    // Remove stale orphaned UAPI sockets for non-existent interfaces
    QDir uapiDir(u"/var/run/amneziawg"_s);
    if (uapiDir.exists()) {
        for (const QString& sock : uapiDir.entryList({u"*.sock"_s}, QDir::System | QDir::Files)) {
            const QString ifName = sock.left(sock.size() - 5);
            if (ipc::isValidTunnelInterfaceName(ifName)
                && ::if_nametoindex(ifName.toLatin1().constData()) == 0) {
                QFile::remove(uapiDir.filePath(sock));
            }
        }
    }
}

void TunnelDaemon::wipeStoredSecrets() {
    crypto::secureWipe(m_activeRequest.config.iface.privateKey);
    crypto::secureWipe(m_activeRequest.config.peer.presharedKey);
    crypto::secureWipe(m_activeRequest.config.iface.obfuscation.headerProtectionKey);
}

std::expected<QString, QString> TunnelDaemon::resolveEndpointHost(const QString& host) const {
    const QString trimmed = host.trimmed();
    QHostAddress ip;
    if (ip.setAddress(trimmed)) {
        return ip.toString();
    }
    const QHostInfo info = QHostInfo::fromName(trimmed);
    if (info.error() == QHostInfo::NoError && !info.addresses().isEmpty()) {
        for (const auto& addr : info.addresses()) {
            if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
                QString resolved = addr.toString();
                m_endpointIpCache.insert(trimmed, resolved);
                return resolved;
            }
        }
        QString resolved = info.addresses().first().toString();
        m_endpointIpCache.insert(trimmed, resolved);
        return resolved;
    }
    // Fallback to cached endpoint IP when strict kill switch blocks outbound DNS
    if (const auto it = m_endpointIpCache.constFind(trimmed); it != m_endpointIpCache.cend()) {
        log::info(u"Daemon"_s, u"Using cached endpoint IP %1 for %2"_s.arg(it.value(), trimmed));
        return it.value();
    }
    return std::unexpected(u"Failed to resolve VPN endpoint '%1': %2"_s.arg(trimmed, info.errorString()));
}

QStringList TunnelDaemon::computeTunnelAllowedIps(const ipc::ActivateRequest& req) const {
    return req.config.peer.allowedIps.isEmpty()
        ? QStringList{u"0.0.0.0/0"_s, u"::/0"_s}
        : req.config.peer.allowedIps;
}

QStringList TunnelDaemon::computeIncludedCidrs(const ipc::ActivateRequest& req) const {
    QStringList included;
    if (req.splitTunnel.mode == ipc::SplitTunnelMode::IncludeOnly) {
        for (const QString& cidr : req.splitTunnel.cidrs) {
            if (auto p = net::parsePrefix(cidr)) {
                included.append(p->toString());
            }
        }
        for (const QString& ip : req.splitTunnel.resolvedDomainIps) {
            if (auto p = net::parsePrefix(ip)) {
                included.append(p->toString());
            }
        }
    }
    included.removeDuplicates();
    return included;
}

QStringList TunnelDaemon::computeExcludedCidrs(
    const ipc::ActivateRequest& req,
    const QString& endpointIp) const {
    QStringList excluded;
    if (auto epPrefix = net::parsePrefix(endpointIp)) {
        excluded.append(epPrefix->toString());
    }

    if (req.splitTunnel.mode == ipc::SplitTunnelMode::ExcludeListed) {
        for (const QString& cidr : req.splitTunnel.cidrs) {
            if (auto p = net::parsePrefix(cidr)) {
                excluded.append(p->toString());
            }
        }
        for (const QString& ip : req.splitTunnel.resolvedDomainIps) {
            if (auto p = net::parsePrefix(ip)) {
                excluded.append(p->toString());
            }
        }
    }

    excluded.removeDuplicates();
    return excluded;
}

bool TunnelDaemon::activeTunnelHasIpv6() const {
    for (const auto& a : m_activeRequest.config.iface.addresses) {
        if (auto p = net::parsePrefix(a); p && p->family == net::IpFamily::IPv6) {
            return true;
        }
    }
    return false;
}

FirewallContext TunnelDaemon::buildFirewallContext(bool connected) const {
    FirewallContext fctx;
    fctx.tunnelInterface = m_snapshot.interfaceName;
    fctx.endpointIp = m_resolvedEndpointIp;
    fctx.endpointPort = m_activeRequest.config.peer.endpointPort;
    fctx.dnsServers = m_activeRequest.config.iface.dnsServers;
    fctx.excludedCidrs = computeExcludedCidrs(m_activeRequest, m_resolvedEndpointIp);
    fctx.includedCidrs = computeIncludedCidrs(m_activeRequest);
    fctx.appCgroups = m_activeRequest.splitTunnel.appCgroups;
    fctx.splitMode = m_activeRequest.splitTunnel.mode;
    fctx.bypassLan = m_activeRequest.splitTunnel.bypassLan;
    fctx.hasProcessSplitCgroup = m_processBypass.isActive();
    fctx.tunnelHasIpv6 = activeTunnelHasIpv6();
    fctx.tunnelConnected = connected;
    return fctx;
}

std::expected<void, QString> TunnelDaemon::applyRoutingAndSplit(int ifIndex) {
    const auto& st = m_activeRequest.splitTunnel;
    const bool splitActive = (st.mode != ipc::SplitTunnelMode::AllTraffic);
    const bool hasV6 = activeTunnelHasIpv6();

    // 1. Manage cgroup v2 process assignment scoped to requesting desktop user UID
    if (splitActive && !st.excludedApps.isEmpty()) {
        if (auto bpRes = m_processBypass.start(st.excludedApps, m_ownerUid); !bpRes) {
            log::warning(u"SplitApp"_s, u"App split cgroup warning: %1"_s.arg(bpRes.error()));
        }
    } else {
        m_processBypass.stop();
    }

    const bool hasAppRules = splitActive && (m_processBypass.isActive() || !st.appCgroups.isEmpty());

    // 2. Apply policy routing tables & FIB rules
    PolicyRoutingConfig rcfg;
    rcfg.tunnelIfIndex = ifIndex;
    rcfg.tunnelIfName = m_snapshot.interfaceName;
    rcfg.mode = st.mode;
    rcfg.tunnelAllowedCidrs = computeTunnelAllowedIps(m_activeRequest);
    rcfg.includedCidrs = computeIncludedCidrs(m_activeRequest);
    rcfg.excludedCidrs = computeExcludedCidrs(m_activeRequest, m_resolvedEndpointIp);
    rcfg.hasAppRules = hasAppRules;
    rcfg.bypassLan = st.bypassLan;
    rcfg.blockIpv6Leaks = m_killSwitchPolicy.blockIpv6Leaks;
    rcfg.tunnelHasIpv6 = hasV6;

    if (auto routeRes = m_routes.setupPolicyRouting(rcfg); !routeRes) {
        return routeRes;
    }

    // 3. DNS handling (filter IPv6 DNS if tunnel is IPv4-only + IPv6 leak block enabled)
    if (st.mode == ipc::SplitTunnelMode::IncludeOnly) {
        if (auto r = m_dns.restoreDns(); !r) {
            log::warning(u"DNS"_s, u"DNS restore warning: %1"_s.arg(r.error()));
        }
    } else if (!m_activeRequest.config.iface.dnsServers.isEmpty()) {
        const bool allowIpv6Dns = hasV6 || !m_killSwitchPolicy.blockIpv6Leaks;
        if (auto dnsRes = m_dns.applyDns(ifIndex, m_activeRequest.config.iface.dnsServers, allowIpv6Dns); !dnsRes) {
            log::warning(u"DNS"_s, u"DNS setup warning: %1"_s.arg(dnsRes.error()));
        }
    }

    // 4. Atomically apply both split-tunneling and Kill Switch tables in ONE nftables transaction
    const FirewallContext fctx = buildFirewallContext(true);
    if (auto fwRes = m_firewall.applyCombined(m_killSwitchPolicy, fctx); !fwRes) {
        m_snapshot.killSwitchArmed = m_firewall.isArmed();
        if (m_killSwitchPolicy.enabled) {
            // Fail closed: never allow a tunnel to stay active without requested Kill Switch protection
            return std::unexpected(u"Kill Switch setup failed (aborted for safety): %1"_s.arg(fwRes.error()));
        }
        log::warning(u"Firewall"_s, u"App split nftables warning: %1"_s.arg(fwRes.error()));
    } else {
        m_snapshot.killSwitchArmed = m_firewall.isArmed();
    }

    return {};
}

void TunnelDaemon::setState(ipc::TunnelState state, const QString& err) {
    m_snapshot.state = state;
    m_snapshot.lastError = err;
    emit stateChanged(m_snapshot);
}

std::expected<void, QString> TunnelDaemon::activate(
    const ipc::ActivateRequest& request,
    std::optional<uint32_t> ownerUid) {
    const bool switching = (m_backend && m_backend->isActive());
    if (switching) {
        if (auto r = deactivate(true); !r) {
            log::warning(u"Daemon"_s, u"Pre-switch deactivate warning: %1"_s.arg(r.error()));
        }
    }

    const auto report = request.config.validate();
    if (!report.valid) {
        const QString err = report.errorMessages().join(u"; "_s);
        setState(ipc::TunnelState::Error, err);
        return std::unexpected(err);
    }

    const QString ifName = request.interfaceName.trimmed().isEmpty()
        ? u"lethe0"_s
        : request.interfaceName.trimmed();
    if (!ipc::isValidTunnelInterfaceName(ifName)) {
        const QString err = u"Invalid tunnel interface name '%1'"_s.arg(ifName);
        setState(ipc::TunnelState::Error, err);
        return std::unexpected(err);
    }

    // Refuse hijacking an already-existing physical/system network interface (e.g. eth0, wlan0, lo, wg0)
    if (!request.simulateBackend && ::if_nametoindex(ifName.toLatin1().constData()) != 0) {
        const QString err = u"Interface '%1' already exists on host — choose a dedicated tunnel name (e.g. lethe0)"_s
                                .arg(ifName);
        setState(ipc::TunnelState::Error, err);
        return std::unexpected(err);
    }

    m_activeRequest = request;
    m_killSwitchPolicy = request.killSwitch;
    m_usingSimulation = request.simulateBackend;
    m_ownerUid = ownerUid;
    m_activeIfIndex = 0;

    m_snapshot = ipc::TelemetrySnapshot{};
    m_snapshot.activeProfileId = request.profileId;
    m_snapshot.activeProfileName = request.config.name;
    m_snapshot.interfaceName = ifName;
    m_snapshot.protocolVersion = protocol::versionToTag(request.config.detectVersion());
    m_snapshot.assignedIp = request.config.iface.addresses.value(0);
    m_snapshot.endpoint = request.config.peer.endpointString();
    m_snapshot.killSwitchArmed = m_usingSimulation ? m_killSwitchPolicy.enabled : m_firewall.isArmed();

    setState(ipc::TunnelState::Connecting);

    if (m_usingSimulation) {
        m_resolvedEndpointIp = request.config.peer.endpointHost;
    } else {
        auto resolved = resolveEndpointHost(request.config.peer.endpointHost);
        if (!resolved) {
            wipeStoredSecrets();
            setState(ipc::TunnelState::Error, resolved.error());
            return std::unexpected(resolved.error());
        }
        m_resolvedEndpointIp = *resolved;
    }

    const QStringList allowedIps = computeTunnelAllowedIps(request);

    if (m_usingSimulation) {
        m_backend = std::make_unique<MockTunnelBackend>();
    } else {
        m_backend = std::make_unique<AmneziaWgGoBackend>();
    }
    m_snapshot.backendName = m_backend->name();

    auto upRes = m_backend->up(ifName, request.config, m_resolvedEndpointIp, allowedIps);
    // Wipe raw secret keys from daemon heap immediately after handing them to UAPI
    wipeStoredSecrets();
    if (!upRes) {
        setState(ipc::TunnelState::Error, upRes.error());
        m_backend.reset();
        return std::unexpected(upRes.error());
    }

    if (!m_usingSimulation) {
        if (auto cfgRes = m_routes.configureInterface(ifName, request.config.iface.addresses, request.config.iface.mtu);
            !cfgRes) {
            (void)m_backend->down(ifName);
            m_backend.reset();
            setState(ipc::TunnelState::Error, cfgRes.error());
            return std::unexpected(cfgRes.error());
        }

        auto ifIdx = m_routes.interfaceIndex(ifName);
        if (!ifIdx) {
            (void)m_backend->down(ifName);
            m_backend.reset();
            setState(ipc::TunnelState::Error, ifIdx.error());
            return std::unexpected(ifIdx.error());
        }
        m_activeIfIndex = *ifIdx;

        if (auto splitRes = applyRoutingAndSplit(m_activeIfIndex); !splitRes) {
            m_processBypass.stop();
            (void)m_firewall.teardownAppSplit();
            (void)m_dns.restoreDns();
            m_routes.rollbackAllRoutes();
            (void)m_backend->down(ifName);
            m_backend.reset();
            m_activeIfIndex = 0;
            if (m_killSwitchPolicy.enabled && m_killSwitchPolicy.strictMode) {
                FirewallContext strictCtx;
                strictCtx.tunnelConnected = false;
                if (auto sr = m_firewall.apply(m_killSwitchPolicy, strictCtx); !sr) {
                    log::error(u"Firewall"_s, u"Failed re-arming strict Kill Switch after rollback: %1"_s.arg(sr.error()));
                }
            }
            m_snapshot.killSwitchArmed = m_firewall.isArmed();
            setState(ipc::TunnelState::Error, splitRes.error());
            return std::unexpected(splitRes.error());
        }
    } else {
        m_snapshot.killSwitchArmed = m_killSwitchPolicy.enabled;
    }

    m_lastRxBytes = 0;
    m_lastTxBytes = 0;
    m_rateTimer.start();
    m_handshakeWaitTimer.start();
    setState(ipc::TunnelState::Handshaking);

    m_pollTimer.start(200);
    return {};
}

std::expected<void, QString> TunnelDaemon::deactivate(bool switchingProfile) {
    m_pollTimer.stop();

    const bool hasActiveWork = m_backend || m_activeIfIndex > 0 || m_processBypass.isActive()
        || m_firewall.isSplitArmed()
        || m_snapshot.state != ipc::TunnelState::Disconnected;
    if (!hasActiveWork) {
        // Already disconnected: avoid redundant nft / route / DNS teardown calls
        const bool keepStrict = m_killSwitchPolicy.enabled && m_killSwitchPolicy.strictMode;
        if (!m_usingSimulation && !keepStrict && m_firewall.isArmed()) {
            if (auto r = m_firewall.teardown(); !r) {
                log::warning(u"Firewall"_s, u"Kill switch teardown warning: %1"_s.arg(r.error()));
            }
        }
        m_snapshot.killSwitchArmed = m_usingSimulation ? keepStrict : m_firewall.isArmed();
        return {};
    }

    if (m_snapshot.state != ipc::TunnelState::Disconnected) {
        setState(ipc::TunnelState::Disconnecting);
    }

    if (!m_usingSimulation) {
        m_processBypass.stop();
        if (auto r = m_firewall.teardownAppSplit(); !r) {
            log::warning(u"Firewall"_s, u"App split teardown warning: %1"_s.arg(r.error()));
        }
        if (auto r = m_dns.restoreDns(); !r) {
            log::warning(u"DNS"_s, u"DNS restore warning: %1"_s.arg(r.error()));
        }
        m_routes.rollbackAllRoutes();

        // Keep Kill Switch armed in block-all mode if strictMode OR while switching profiles with Kill Switch on
        const bool keepKillSwitch = m_killSwitchPolicy.enabled
            && (m_killSwitchPolicy.strictMode || switchingProfile);
        if (keepKillSwitch) {
            FirewallContext lockdownCtx;
            lockdownCtx.tunnelConnected = false;
            ipc::KillSwitchPolicy lockdownPolicy = m_killSwitchPolicy;
            lockdownPolicy.strictMode = true; // Temporarily enforce disconnected drop during profile switch
            if (auto r = m_firewall.apply(lockdownPolicy, lockdownCtx); !r) {
                log::error(u"Firewall"_s, u"Failed arming disconnected Kill Switch: %1"_s.arg(r.error()));
            }
        } else if (m_firewall.isArmed()) {
            if (auto r = m_firewall.teardown(); !r) {
                log::warning(u"Firewall"_s, u"Kill switch teardown warning: %1"_s.arg(r.error()));
            }
        }
    }

    if (m_backend) {
        if (auto r = m_backend->down(m_snapshot.interfaceName); !r) {
            log::warning(u"Backend"_s, u"Backend down warning: %1"_s.arg(r.error()));
        }
        m_backend.reset();
    }
    m_activeIfIndex = 0;
    wipeStoredSecrets();

    const bool armedAfter = m_usingSimulation
        ? (m_killSwitchPolicy.enabled && (m_killSwitchPolicy.strictMode || switchingProfile))
        : m_firewall.isArmed();

    m_snapshot = ipc::TelemetrySnapshot{};
    m_snapshot.state = ipc::TunnelState::Disconnected;
    m_snapshot.killSwitchArmed = armedAfter;
    emit stateChanged(m_snapshot);
    return {};
}

std::expected<void, QString> TunnelDaemon::updateKillSwitch(const ipc::KillSwitchPolicy& policy) {
    m_killSwitchPolicy = policy;

    if (m_usingSimulation) {
        const bool connected = (m_snapshot.state == ipc::TunnelState::Connected
                                || m_snapshot.state == ipc::TunnelState::Handshaking);
        m_snapshot.killSwitchArmed = policy.enabled && (connected || policy.strictMode);
        emit telemetryUpdated(m_snapshot);
        return {};
    }

    const bool connected = m_backend && m_backend->isActive();
    const FirewallContext fctx = buildFirewallContext(connected);

    if (!policy.enabled || (!connected && !policy.strictMode)) {
        auto res = m_firewall.teardown();
        m_snapshot.killSwitchArmed = m_firewall.isArmed();
        emit telemetryUpdated(m_snapshot);
        return res;
    }

    auto res = m_firewall.apply(policy, fctx);
    m_snapshot.killSwitchArmed = m_firewall.isArmed();
    emit telemetryUpdated(m_snapshot);
    return res;
}

std::expected<void, QString> TunnelDaemon::updateSplitTunnel(
    const ipc::SplitTunnelPolicy& policy,
    std::optional<uint32_t> ownerUid) {
    const ipc::SplitTunnelPolicy prevPolicy = m_activeRequest.splitTunnel;
    const auto prevOwnerUid = m_ownerUid;
    m_activeRequest.splitTunnel = policy;
    if (ownerUid.has_value()) {
        m_ownerUid = ownerUid;
    }
    if (m_usingSimulation || !m_backend || !m_backend->isActive()) {
        return {};
    }

    int ifIndex = m_activeIfIndex;
    if (ifIndex <= 0) {
        if (auto idx = m_routes.interfaceIndex(m_snapshot.interfaceName)) {
            ifIndex = *idx;
            m_activeIfIndex = ifIndex;
        } else {
            m_activeRequest.splitTunnel = prevPolicy;
            m_ownerUid = prevOwnerUid;
            return std::unexpected(idx.error());
        }
    }

    auto res = applyRoutingAndSplit(ifIndex);
    if (!res) {
        // Roll back to previous working split-tunnel policy on failure
        log::warning(u"Daemon"_s, u"Split tunnel update failed (%1) — rolling back to previous policy"_s.arg(res.error()));
        m_activeRequest.splitTunnel = prevPolicy;
        m_ownerUid = prevOwnerUid;
        (void)applyRoutingAndSplit(ifIndex);
    }
    return res;
}

ipc::TelemetrySnapshot TunnelDaemon::currentTelemetry() const {
    return m_snapshot;
}

void TunnelDaemon::pollBackend() {
    if (!m_backend || !m_backend->isActive()) {
        m_pollTimer.stop();
        if (!m_usingSimulation) {
            m_processBypass.stop();
            (void)m_firewall.teardownAppSplit();
            (void)m_dns.restoreDns();
            m_routes.rollbackAllRoutes();
            // Fail-closed: on UNEXPECTED backend crash, keep Kill Switch armed whenever Kill Switch is enabled!
            if (m_killSwitchPolicy.enabled) {
                FirewallContext lockdownCtx;
                lockdownCtx.tunnelConnected = false;
                ipc::KillSwitchPolicy lockdownPolicy = m_killSwitchPolicy;
                lockdownPolicy.strictMode = true;
                if (auto r = m_firewall.apply(lockdownPolicy, lockdownCtx); !r) {
                    log::error(u"Firewall"_s, u"Failed enforcing fail-closed Kill Switch on backend crash: %1"_s.arg(r.error()));
                }
            } else if (m_firewall.isArmed()) {
                (void)m_firewall.teardown();
            }
        }
        m_backend.reset();
        m_activeIfIndex = 0;
        m_snapshot.killSwitchArmed = m_usingSimulation ? m_killSwitchPolicy.enabled : m_firewall.isArmed();
        setState(ipc::TunnelState::Error, u"Tunnel backend process exited unexpectedly"_s);
        return;
    }

    // Back off 200ms handshake polling to 1000ms after 10 seconds so dead endpoints don't spin UAPI
    if (m_snapshot.state == ipc::TunnelState::Handshaking
        && m_pollTimer.interval() < 1000
        && m_handshakeWaitTimer.isValid()
        && m_handshakeWaitTimer.elapsed() > 10000) {
        m_pollTimer.setInterval(1000);
    }

    auto st = m_backend->queryStatus(m_snapshot.interfaceName);
    if (!st) {
        log::warning(u"Daemon"_s, u"Telemetry poll error: %1"_s.arg(st.error()));
        return;
    }
    if (st->errCode != 0) {
        log::warning(u"Daemon"_s, u"UAPI telemetry reported errno=%1"_s.arg(st->errCode));
        return;
    }

    if (st->peers.isEmpty()) {
        return;
    }

    const auto& peer = st->peers.first();
    const qint64 elapsedMs = std::max<qint64>(1, m_rateTimer.restart());
    const double seconds = static_cast<double>(elapsedMs) / 1000.0;

    if (peer.rxBytes >= m_lastRxBytes) {
        m_snapshot.rxBytesPerSec = static_cast<double>(peer.rxBytes - m_lastRxBytes) / seconds;
    } else {
        m_snapshot.rxBytesPerSec = 0.0;
    }
    if (peer.txBytes >= m_lastTxBytes) {
        m_snapshot.txBytesPerSec = static_cast<double>(peer.txBytes - m_lastTxBytes) / seconds;
    } else {
        m_snapshot.txBytesPerSec = 0.0;
    }
    m_lastRxBytes = peer.rxBytes;
    m_lastTxBytes = peer.txBytes;

    m_snapshot.rxBytes = peer.rxBytes;
    m_snapshot.txBytes = peer.txBytes;
    m_snapshot.lastHandshakeMs = peer.lastHandshakeMs;

    if (m_snapshot.state == ipc::TunnelState::Handshaking && peer.lastHandshakeMs > 0) {
        m_snapshot.connectedSinceMs = QDateTime::currentMSecsSinceEpoch();
        m_pollTimer.setInterval(1000);
        log::info(u"Daemon"_s, u"Handshake complete with %1 (%2)"_s.arg(
            m_snapshot.endpoint, m_snapshot.protocolVersion));
        setState(ipc::TunnelState::Connected);
        return;
    }

    emit telemetryUpdated(m_snapshot);
}

ipc::DoctorReport TunnelDaemon::runDoctor() const {
    ipc::DoctorReport r;
    r.daemonReachable = true;
    r.daemonPrivileged = (::geteuid() == 0);
    r.amneziaWgGoPath = AmneziaWgGoBackend::locateBinary();
    r.kernelAwgAvailable = AmneziaWgGoBackend::isKernelModuleLoaded();
    r.tunDeviceAvailable = QFileInfo::exists(u"/dev/net/tun"_s);
    r.systemdResolvedAvailable = DnsManager::isSystemdResolvedAvailable();
    r.nftablesAvailable = FirewallManager::isNftAvailable();
    r.iptablesAvailable = FirewallManager::isIptablesAvailable();
    r.activeBackend = m_backend ? m_backend->name() : u"idle"_s;

    r.checks.append({u"Daemon Privileges"_s, r.daemonPrivileged,
                     r.daemonPrivileged ? u"Running with CAP_NET_ADMIN / root"_s
                                        : u"Running unprivileged (simulation mode supported; use systemd lethed for real tunnels)"_s});
    r.checks.append({u"amneziawg-go Binary"_s, !r.amneziaWgGoPath.isEmpty(),
                     r.amneziaWgGoPath.isEmpty() ? u"Not found in PATH — install amneziawg-go to establish live tunnels"_s
                                                 : r.amneziaWgGoPath});
    r.checks.append({u"Kernel amneziawg Module"_s, r.kernelAwgAvailable,
                     r.kernelAwgAvailable ? u"Loaded in /proc/modules"_s : u"Not loaded (userspace amneziawg-go will be used)"_s});
    r.checks.append({u"TUN Device (/dev/net/tun)"_s, r.tunDeviceAvailable,
                     r.tunDeviceAvailable ? u"Available"_s : u"Missing /dev/net/tun"_s});
    r.checks.append({u"systemd-resolved D-Bus"_s, r.systemdResolvedAvailable,
                     r.systemdResolvedAvailable ? u"org.freedesktop.resolve1 reachable"_s : u"Not active on system D-Bus"_s});
    r.checks.append({u"nftables Kill Switch"_s, r.nftablesAvailable,
                     r.nftablesAvailable ? u"nft binary available (atomic inet lethe_guard table)"_s
                                         : u"nft binary missing"_s});
    return r;
}

} // namespace lethe::daemon
