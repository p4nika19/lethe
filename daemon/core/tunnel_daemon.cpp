#include "daemon/core/tunnel_daemon.h"

#include "common/logging/logger.h"
#include "common/network/cidr.h"
#include "daemon/backend/amneziawg_go_backend.h"
#include "daemon/backend/mock_backend.h"

#include <QDateTime>
#include <QFileInfo>
#include <QHostAddress>
#include <QHostInfo>
#include <QRegularExpression>

#include <unistd.h>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

TunnelDaemon::TunnelDaemon(QObject* parent) : QObject(parent) {
    connect(&m_pollTimer, &QTimer::timeout, this, &TunnelDaemon::pollBackend);
}

TunnelDaemon::~TunnelDaemon() {
    (void)deactivate();
}

QString TunnelDaemon::resolveEndpointHost(const QString& host) const {
    QHostAddress ip;
    if (ip.setAddress(host.trimmed())) {
        return ip.toString();
    }
    const QHostInfo info = QHostInfo::fromName(host.trimmed());
    if (info.error() == QHostInfo::NoError && !info.addresses().isEmpty()) {
        for (const auto& addr : info.addresses()) {
            if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
                return addr.toString();
            }
        }
        return info.addresses().first().toString();
    }
    return host.trimmed();
}

QStringList TunnelDaemon::computeTunnelAllowedIps(const ipc::ActivateRequest& req) const {
    // Always keep the peer's cryptokey AllowedIPs broad (from config, e.g. 0.0.0.0/0)
    // so live switching between AllTraffic / IncludeOnly / ExcludeListed works seamlessly
    // via netlink policy routing + nftables without restarting amneziawg-go.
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

    if (req.splitTunnel.mode == ipc::SplitTunnelMode::ExcludeListed
        && !req.config.peer.hasCustomAllowedIps()) {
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

FirewallContext TunnelDaemon::buildFirewallContext(bool connected) const {
    bool hasV6 = false;
    for (const auto& a : m_activeRequest.config.iface.addresses) {
        if (auto p = net::parsePrefix(a); p && p->family == net::IpFamily::IPv6) {
            hasV6 = true;
        }
    }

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
    fctx.tunnelHasIpv6 = hasV6;
    fctx.tunnelConnected = connected;
    return fctx;
}

std::expected<void, QString> TunnelDaemon::applyRoutingAndSplit(int ifIndex) {
    const auto& st = m_activeRequest.splitTunnel;
    const bool splitActive = (st.mode != ipc::SplitTunnelMode::AllTraffic);

    // 1. Manage cgroup v2 process assignment (only active in IncludeOnly / ExcludeListed)
    if (splitActive && !st.excludedApps.isEmpty()) {
        if (auto bpRes = m_processBypass.start(st.excludedApps); !bpRes) {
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

    if (auto routeRes = m_routes.setupPolicyRouting(rcfg); !routeRes) {
        return routeRes;
    }

    // 3. DNS handling:
    // - AllTraffic / ExcludeListed: set system DNS to tunnel DNS.
    // - IncludeOnly: preserve host DNS for direct apps; included apps get port 53 DNAT'd to tunnel DNS via nftables.
    if (st.mode == ipc::SplitTunnelMode::IncludeOnly) {
        (void)m_dns.restoreDns();
    } else if (!m_activeRequest.config.iface.dnsServers.isEmpty()) {
        if (auto dnsRes = m_dns.applyDns(ifIndex, m_activeRequest.config.iface.dnsServers); !dnsRes) {
            log::warning(u"DNS"_s, u"DNS setup warning: %1"_s.arg(dnsRes.error()));
        }
    }

    // 4. Apply nftables split-tunneling table (cgroup mark + masquerade + MSS clamp + IncludeOnly DNS DNAT)
    const FirewallContext fctx = buildFirewallContext(true);
    if (auto splitFw = m_firewall.applyAppSplit(fctx); !splitFw) {
        log::warning(u"Firewall"_s, u"App split nftables warning: %1"_s.arg(splitFw.error()));
    }

    // 5. Apply / refresh Kill Switch table if enabled
    if (m_killSwitchPolicy.enabled) {
        if (auto fwRes = m_firewall.apply(m_killSwitchPolicy, fctx); !fwRes) {
            log::warning(u"Firewall"_s, u"Kill Switch warning: %1"_s.arg(fwRes.error()));
        } else {
            m_snapshot.killSwitchArmed = m_firewall.isArmed();
        }
    }

    return {};
}

void TunnelDaemon::setState(ipc::TunnelState state, const QString& err) {
    m_snapshot.state = state;
    m_snapshot.lastError = err;
    emit stateChanged(m_snapshot);
}

std::expected<void, QString> TunnelDaemon::activate(const ipc::ActivateRequest& request) {
    if (m_backend && m_backend->isActive()) {
        (void)deactivate();
    }

    const auto report = request.config.validate();
    if (!report.valid) {
        const QString err = report.errorMessages().join(u"; "_s);
        setState(ipc::TunnelState::Error, err);
        return std::unexpected(err);
    }

    m_activeRequest = request;
    m_killSwitchPolicy = request.killSwitch;
    m_usingSimulation = request.simulateBackend;
    m_activeIfIndex = 0;

    const QString ifName = request.interfaceName.trimmed().isEmpty()
        ? u"lethe0"_s
        : request.interfaceName.trimmed();
    static const QRegularExpression ifNameRe(uR"(^[A-Za-z0-9_-]{1,15}$)"_s);
    if (!ifNameRe.match(ifName).hasMatch()) {
        const QString err = u"Invalid tunnel interface name '%1'"_s.arg(ifName);
        setState(ipc::TunnelState::Error, err);
        return std::unexpected(err);
    }

    m_snapshot = ipc::TelemetrySnapshot{};
    m_snapshot.activeProfileId = request.profileId;
    m_snapshot.activeProfileName = request.config.name;
    m_snapshot.interfaceName = ifName;
    m_snapshot.protocolVersion = protocol::versionToTag(request.config.detectVersion());
    m_snapshot.assignedIp = request.config.iface.addresses.value(0);
    m_snapshot.endpoint = request.config.peer.endpointString();

    setState(ipc::TunnelState::Connecting);

    m_resolvedEndpointIp = m_usingSimulation
        ? request.config.peer.endpointHost
        : resolveEndpointHost(request.config.peer.endpointHost);

    const QStringList allowedIps = computeTunnelAllowedIps(request);

    if (m_usingSimulation) {
        m_backend = std::make_unique<MockTunnelBackend>();
    } else {
        m_backend = std::make_unique<AmneziaWgGoBackend>();
    }
    m_snapshot.backendName = m_backend->name();

    if (auto upRes = m_backend->up(ifName, request.config, m_resolvedEndpointIp, allowedIps); !upRes) {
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
            m_routes.rollbackAllRoutes();
            (void)m_backend->down(ifName);
            m_backend.reset();
            m_activeIfIndex = 0;
            setState(ipc::TunnelState::Error, splitRes.error());
            return std::unexpected(splitRes.error());
        }
    } else {
        m_snapshot.killSwitchArmed = m_killSwitchPolicy.enabled;
    }

    m_lastRxBytes = 0;
    m_lastTxBytes = 0;
    m_rateTimer.start();
    setState(ipc::TunnelState::Handshaking);

    m_pollTimer.start(200);
    return {};
}

std::expected<void, QString> TunnelDaemon::deactivate() {
    m_pollTimer.stop();

    if (m_snapshot.state != ipc::TunnelState::Disconnected) {
        setState(ipc::TunnelState::Disconnecting);
    }

    if (!m_usingSimulation) {
        m_processBypass.stop();
        (void)m_firewall.teardownAppSplit();
        (void)m_dns.restoreDns();
        m_routes.rollbackAllRoutes();

        if (m_killSwitchPolicy.enabled && m_killSwitchPolicy.strictMode) {
            FirewallContext strictCtx;
            strictCtx.tunnelConnected = false;
            (void)m_firewall.apply(m_killSwitchPolicy, strictCtx);
        } else {
            (void)m_firewall.teardown();
        }
    }

    if (m_backend) {
        (void)m_backend->down(m_snapshot.interfaceName);
        m_backend.reset();
    }
    m_activeIfIndex = 0;

    const bool strictArmed = m_usingSimulation
        ? (m_killSwitchPolicy.enabled && m_killSwitchPolicy.strictMode)
        : m_firewall.isArmed();

    m_snapshot = ipc::TelemetrySnapshot{};
    m_snapshot.state = ipc::TunnelState::Disconnected;
    m_snapshot.killSwitchArmed = strictArmed;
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

std::expected<void, QString> TunnelDaemon::updateSplitTunnel(const ipc::SplitTunnelPolicy& policy) {
    m_activeRequest.splitTunnel = policy;
    if (m_usingSimulation || !m_backend || !m_backend->isActive()) {
        return {};
    }

    int ifIndex = m_activeIfIndex;
    if (ifIndex <= 0) {
        if (auto idx = m_routes.interfaceIndex(m_snapshot.interfaceName)) {
            ifIndex = *idx;
            m_activeIfIndex = ifIndex;
        } else {
            return std::unexpected(idx.error());
        }
    }

    return applyRoutingAndSplit(ifIndex);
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
            if (m_killSwitchPolicy.enabled && m_killSwitchPolicy.strictMode) {
                FirewallContext strictCtx;
                strictCtx.tunnelConnected = false;
                (void)m_firewall.apply(m_killSwitchPolicy, strictCtx);
            } else {
                (void)m_firewall.teardown();
            }
        }
        m_backend.reset();
        m_activeIfIndex = 0;
        setState(ipc::TunnelState::Error, u"Tunnel backend process exited unexpectedly"_s);
        return;
    }

    auto st = m_backend->queryStatus(m_snapshot.interfaceName);
    if (!st) {
        log::warning(u"Daemon"_s, u"Telemetry poll error: %1"_s.arg(st.error()));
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
    }
    if (peer.txBytes >= m_lastTxBytes) {
        m_snapshot.txBytesPerSec = static_cast<double>(peer.txBytes - m_lastTxBytes) / seconds;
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
