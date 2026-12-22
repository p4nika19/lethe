#include "daemon/network/netlink_route_manager.h"

#include "common/logging/logger.h"

#include <QFile>

#include <arpa/inet.h>
#include <linux/fib_rules.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstring>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

namespace {

void addAttr(nlmsghdr* nlh, size_t maxLen, uint16_t type, const void* data, size_t dataLen) {
    const size_t len = RTA_LENGTH(dataLen);
    if (NLMSG_ALIGN(nlh->nlmsg_len) + RTA_ALIGN(len) > maxLen) {
        return;
    }
    auto* rta = reinterpret_cast<rtattr*>(
        reinterpret_cast<char*>(nlh) + NLMSG_ALIGN(nlh->nlmsg_len));
    rta->rta_type = type;
    rta->rta_len = static_cast<uint16_t>(len);
    if (dataLen > 0) {
        std::memcpy(RTA_DATA(rta), data, dataLen);
    }
    nlh->nlmsg_len = static_cast<uint32_t>(NLMSG_ALIGN(nlh->nlmsg_len) + RTA_ALIGN(len));
}

QByteArray addressBytes(const QHostAddress& addr, net::IpFamily family) {
    if (family == net::IpFamily::IPv4) {
        uint32_t v4 = htonl(addr.toIPv4Address());
        return QByteArray(reinterpret_cast<const char*>(&v4), 4);
    }
    const Q_IPV6ADDR v6 = addr.toIPv6Address();
    return QByteArray(reinterpret_cast<const char*>(v6.c), 16);
}

QString ifIndexToName(int idx) {
    if (idx <= 0) {
        return {};
    }
    char nameBuf[IFNAMSIZ]{};
    if (::if_indextoname(static_cast<unsigned int>(idx), nameBuf)) {
        return QString::fromLatin1(nameBuf);
    }
    return {};
}

bool isVirtualTunnelName(const QString& ifName) {
    return ifName.startsWith(u"amn"_s) || ifName.startsWith(u"lethe"_s)
        || ifName.startsWith(u"wg"_s) || ifName.startsWith(u"tun"_s)
        || ifName.startsWith(u"tap"_s) || ifName == u"lo"_s;
}

std::expected<void, QString> readNetlinkAck(int fd, uint32_t expectedSeq, bool isDelete = false) {
    std::array<char, 8192> buf{};
    while (true) {
        ssize_t n = ::recv(fd, buf.data(), buf.size(), 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(u"Netlink recv failed: %1"_s.arg(QString::fromLocal8Bit(std::strerror(errno))));
        }
        if (n == 0) {
            return std::unexpected(u"Netlink socket closed unexpectedly (EOF)"_s);
        }
        for (auto* nlh = reinterpret_cast<nlmsghdr*>(buf.data());
             NLMSG_OK(nlh, static_cast<size_t>(n));
             nlh = NLMSG_NEXT(nlh, n)) {
            if (nlh->nlmsg_seq != expectedSeq) {
                continue;
            }
            if (nlh->nlmsg_type == NLMSG_ERROR) {
                const auto* err = reinterpret_cast<const nlmsgerr*>(NLMSG_DATA(nlh));
                if (err->error == 0) {
                    return {};
                }
                if (!isDelete && err->error == -EEXIST) {
                    return {};
                }
                if (isDelete && (err->error == -ESRCH || err->error == -ENOENT)) {
                    return {};
                }
                return std::unexpected(
                    u"Netlink operation failed: %1"_s.arg(QString::fromLocal8Bit(std::strerror(-err->error))));
            }
            if (nlh->nlmsg_type == NLMSG_DONE) {
                return {};
            }
        }
    }
}

void writeSysctlValue(const QString& path, const QByteArray& value) {
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Unbuffered)) {
        (void)f.write(value);
    }
}

} // namespace

NetlinkRouteManager::NetlinkRouteManager() = default;

NetlinkRouteManager::~NetlinkRouteManager() {
    rollbackAllRoutes();
    if (m_nlFd >= 0) {
        ::close(m_nlFd);
        m_nlFd = -1;
    }
}

void NetlinkRouteManager::relaxStrictRpFilter(const QString& ifName) {
    if (ifName.isEmpty() || ifName.contains(u'/')) {
        return;
    }
    const QString path = u"/proc/sys/net/ipv4/conf/%1/rp_filter"_s.arg(ifName);
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        const QByteArray cur = f.readAll().trimmed();
        f.close();
        // Strict rp_filter=1 drops asymmetric split-tunnel replies; relax to loose (2)
        if (cur == "1") {
            writeSysctlValue(path, "2\n");
        }
    }
}

std::expected<void, QString> NetlinkRouteManager::ensureSocket() const {
    if (m_nlFd >= 0) {
        return {};
    }
    const int fd = ::socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0) {
        return std::unexpected(u"Failed to open NETLINK_ROUTE socket: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(errno))));
    }

    timeval tv{};
    tv.tv_sec = 3;
    tv.tv_usec = 0;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    sockaddr_nl sa{};
    sa.nl_family = AF_NETLINK;
    if (::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) != 0) {
        const int err = errno;
        ::close(fd);
        return std::unexpected(u"Failed to bind NETLINK_ROUTE socket: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(err))));
    }

    m_nlFd = fd;
    return {};
}

std::expected<int, QString> NetlinkRouteManager::interfaceIndex(const QString& ifName) const {
    const unsigned int idx = ::if_nametoindex(ifName.toLatin1().constData());
    if (idx == 0) {
        return std::unexpected(u"Interface '%1' does not exist"_s.arg(ifName));
    }
    return static_cast<int>(idx);
}

std::expected<void, QString> NetlinkRouteManager::addInterfaceAddress(int ifIndex, const net::IpPrefix& prefix) {
    if (auto ok = ensureSocket(); !ok) {
        return std::unexpected(ok.error());
    }

    struct {
        nlmsghdr nlh;
        ifaddrmsg ifa;
        char buf[256];
    } req{};

    const uint32_t seq = m_seq++;
    req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(ifaddrmsg));
    req.nlh.nlmsg_type = RTM_NEWADDR;
    req.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_CREATE | NLM_F_REPLACE | NLM_F_ACK;
    req.nlh.nlmsg_seq = seq;

    req.ifa.ifa_family = (prefix.family == net::IpFamily::IPv4) ? AF_INET : AF_INET6;
    req.ifa.ifa_prefixlen = static_cast<uint8_t>(prefix.prefixLength);
    req.ifa.ifa_index = static_cast<uint32_t>(ifIndex);
    req.ifa.ifa_scope = RT_SCOPE_UNIVERSE;

    const QByteArray raw = addressBytes(prefix.network, prefix.family);
    addAttr(&req.nlh, sizeof(req), IFA_LOCAL, raw.constData(), static_cast<size_t>(raw.size()));
    addAttr(&req.nlh, sizeof(req), IFA_ADDRESS, raw.constData(), static_cast<size_t>(raw.size()));

    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    if (::sendto(m_nlFd, &req, req.nlh.nlmsg_len, 0,
                 reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0) {
        return std::unexpected(u"Failed to send RTM_NEWADDR: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(errno))));
    }

    return readNetlinkAck(m_nlFd, seq);
}

std::expected<void, QString> NetlinkRouteManager::setLinkMtuAndUp(const QString& ifName, int mtu) {
    const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return std::unexpected(u"Failed to create control socket for link bringup"_s);
    }

    ifreq ifr{};
    const QByteArray nameBytes = ifName.toLatin1();
    std::strncpy(ifr.ifr_name, nameBytes.constData(), IFNAMSIZ - 1);

    if (mtu > 0) {
        ifr.ifr_mtu = mtu;
        if (::ioctl(fd, SIOCSIFMTU, &ifr) != 0) {
            const int err = errno;
            ::close(fd);
            return std::unexpected(u"SIOCSIFMTU(%1) failed: %2"_s.arg(mtu).arg(
                QString::fromLocal8Bit(std::strerror(err))));
        }
    }

    if (::ioctl(fd, SIOCGIFFLAGS, &ifr) != 0) {
        const int err = errno;
        ::close(fd);
        return std::unexpected(u"SIOCGIFFLAGS failed: %1"_s.arg(QString::fromLocal8Bit(std::strerror(err))));
    }

    ifr.ifr_flags = static_cast<short>(ifr.ifr_flags | IFF_UP | IFF_RUNNING);
    if (::ioctl(fd, SIOCSIFFLAGS, &ifr) != 0) {
        const int err = errno;
        ::close(fd);
        return std::unexpected(u"SIOCSIFFLAGS(IFF_UP) failed: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(err))));
    }

    ::close(fd);
    return {};
}

std::expected<void, QString> NetlinkRouteManager::configureInterface(
    const QString& ifName,
    const QStringList& cidrAddresses,
    int mtu) {
    auto ifIdx = interfaceIndex(ifName);
    if (!ifIdx) {
        return std::unexpected(ifIdx.error());
    }

    bool hasIpv6 = false;
    for (const QString& entry : cidrAddresses) {
        auto parsed = net::parsePrefix(entry);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        const QString ipPart = entry.section(u'/', 0, 0).trimmed();
        QHostAddress hostIp;
        hostIp.setAddress(ipPart);
        net::IpPrefix assignPrefix = *parsed;
        assignPrefix.network = hostIp;

        if (assignPrefix.family == net::IpFamily::IPv6) {
            hasIpv6 = true;
        }
        if (auto res = addInterfaceAddress(*ifIdx, assignPrefix); !res) {
            return std::unexpected(u"Failed to assign %1 to %2: %3"_s.arg(entry, ifName, res.error()));
        }
    }

    if (!hasIpv6) {
        net::IpPrefix ula;
        ula.family = net::IpFamily::IPv6;
        ula.network = QHostAddress(u"fd4c:6574:6865::2"_s);
        ula.prefixLength = 64;
        (void)addInterfaceAddress(*ifIdx, ula);
    }

    if (auto res = setLinkMtuAndUp(ifName, mtu); !res) {
        return std::unexpected(res.error());
    }

    relaxStrictRpFilter(ifName);
    writeSysctlValue(u"/proc/sys/net/ipv4/conf/all/src_valid_mark"_s, "1\n");

    log::info(u"Route"_s, u"Interface %1 configured (MTU %2, %3 address(es))"_s
                              .arg(ifName)
                              .arg(mtu)
                              .arg(cidrAddresses.size()));
    return {};
}

std::expected<PhysicalGateway, QString> NetlinkRouteManager::physicalDefaultGateway(net::IpFamily family) const {
    if (auto ok = ensureSocket(); !ok) {
        return std::unexpected(ok.error());
    }

    struct {
        nlmsghdr nlh;
        rtmsg rtm;
    } req{};

    const uint32_t seq = m_seq++;
    req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(rtmsg));
    req.nlh.nlmsg_type = RTM_GETROUTE;
    req.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    req.nlh.nlmsg_seq = seq;
    req.rtm.rtm_family = (family == net::IpFamily::IPv4) ? AF_INET : AF_INET6;
    req.rtm.rtm_table = RT_TABLE_MAIN;

    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    if (::sendto(m_nlFd, &req, req.nlh.nlmsg_len, 0,
                 reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0) {
        return std::unexpected(u"Failed to query default gateway via netlink"_s);
    }

    PhysicalGateway best;
    uint32_t bestPriority = 0xFFFFFFFFU;
    std::array<char, 16384> buf{};
    bool done = false;

    while (!done) {
        ssize_t n = ::recv(m_nlFd, buf.data(), buf.size(), 0);
        if (n <= 0) {
            break;
        }
        for (auto* nlh = reinterpret_cast<nlmsghdr*>(buf.data());
             NLMSG_OK(nlh, static_cast<size_t>(n));
             nlh = NLMSG_NEXT(nlh, n)) {
            if (nlh->nlmsg_seq != seq) {
                continue;
            }
            if (nlh->nlmsg_type == NLMSG_DONE) {
                done = true;
                break;
            }
            if (nlh->nlmsg_type != RTM_NEWROUTE) {
                continue;
            }
            const auto* rtm = reinterpret_cast<const rtmsg*>(NLMSG_DATA(nlh));
            if (rtm->rtm_table != RT_TABLE_MAIN || rtm->rtm_dst_len != 0) {
                continue;
            }

            QHostAddress gw;
            int oif = 0;
            uint32_t priority = 0;
            int attrLen = static_cast<int>(RTM_PAYLOAD(nlh));
            for (const auto* rta = RTM_RTA(rtm); RTA_OK(rta, attrLen); rta = RTA_NEXT(rta, attrLen)) {
                if (rta->rta_type == RTA_GATEWAY) {
                    if (family == net::IpFamily::IPv4 && RTA_PAYLOAD(rta) == 4) {
                        uint32_t v4 = 0;
                        std::memcpy(&v4, RTA_DATA(rta), 4);
                        gw = QHostAddress(ntohl(v4));
                    } else if (family == net::IpFamily::IPv6 && RTA_PAYLOAD(rta) == 16) {
                        Q_IPV6ADDR v6{};
                        std::memcpy(v6.c, RTA_DATA(rta), 16);
                        gw = QHostAddress(v6);
                    }
                } else if (rta->rta_type == RTA_OIF && RTA_PAYLOAD(rta) == 4) {
                    std::memcpy(&oif, RTA_DATA(rta), 4);
                } else if (rta->rta_type == RTA_PRIORITY && RTA_PAYLOAD(rta) == 4) {
                    std::memcpy(&priority, RTA_DATA(rta), 4);
                }
            }

            const QString ifName = ifIndexToName(oif);
            if (!gw.isNull() && !isVirtualTunnelName(ifName) && priority <= bestPriority) {
                bestPriority = priority;
                best.gateway = gw;
                best.ifIndex = oif;
                best.ifName = ifName;
            }
        }
    }

    if (best.gateway.isNull()) {
        return std::unexpected(u"No physical default gateway found in RT_TABLE_MAIN"_s);
    }
    return best;
}

std::expected<void, QString> NetlinkRouteManager::sendRouteChange(
    uint16_t nlmsgType,
    const InstalledRoute& route) {
    if (auto ok = ensureSocket(); !ok) {
        return std::unexpected(ok.error());
    }

    struct {
        nlmsghdr nlh;
        rtmsg rtm;
        char buf[320];
    } req{};

    const uint32_t seq = m_seq++;
    req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(rtmsg));
    req.nlh.nlmsg_type = nlmsgType;
    req.nlh.nlmsg_flags = (nlmsgType == RTM_NEWROUTE)
        ? (NLM_F_REQUEST | NLM_F_CREATE | NLM_F_REPLACE | NLM_F_ACK)
        : (NLM_F_REQUEST | NLM_F_ACK);
    req.nlh.nlmsg_seq = seq;

    req.rtm.rtm_family = (route.prefix.family == net::IpFamily::IPv4) ? AF_INET : AF_INET6;
    req.rtm.rtm_dst_len = static_cast<uint8_t>(route.prefix.prefixLength);
    req.rtm.rtm_table = (route.tableId <= 255U) ? static_cast<uint8_t>(route.tableId) : RT_TABLE_UNSPEC;
    req.rtm.rtm_protocol = RTPROT_BOOT;
    req.rtm.rtm_scope = RT_SCOPE_UNIVERSE;
    req.rtm.rtm_type = route.routeType;

    if (route.tableId > 255U) {
        addAttr(&req.nlh, sizeof(req), RTA_TABLE, &route.tableId, sizeof(route.tableId));
    }
    if (route.prefix.prefixLength > 0) {
        const QByteArray dst = addressBytes(route.prefix.network, route.prefix.family);
        addAttr(&req.nlh, sizeof(req), RTA_DST, dst.constData(), static_cast<size_t>(dst.size()));
    }
    if (route.gateway.has_value()) {
        const QByteArray gw = addressBytes(*route.gateway, route.prefix.family);
        addAttr(&req.nlh, sizeof(req), RTA_GATEWAY, gw.constData(), static_cast<size_t>(gw.size()));
    }
    if (route.ifIndex > 0) {
        const uint32_t oif = static_cast<uint32_t>(route.ifIndex);
        addAttr(&req.nlh, sizeof(req), RTA_OIF, &oif, sizeof(oif));
    }
    if (route.priority > 0) {
        addAttr(&req.nlh, sizeof(req), RTA_PRIORITY, &route.priority, sizeof(route.priority));
    }

    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    if (::sendto(m_nlFd, &req, req.nlh.nlmsg_len, 0,
                 reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0) {
        return std::unexpected(u"Netlink route syscall failed: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(errno))));
    }

    return readNetlinkAck(m_nlFd, seq, nlmsgType == RTM_DELROUTE);
}

std::expected<void, QString> NetlinkRouteManager::sendRuleChange(
    uint16_t nlmsgType,
    const InstalledRule& rule) {
    if (auto ok = ensureSocket(); !ok) {
        return std::unexpected(ok.error());
    }

    struct {
        nlmsghdr nlh;
        fib_rule_hdr frh;
        char buf[256];
    } req{};

    const uint32_t seq = m_seq++;
    req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(fib_rule_hdr));
    req.nlh.nlmsg_type = nlmsgType;
    req.nlh.nlmsg_flags = (nlmsgType == RTM_NEWRULE)
        ? (NLM_F_REQUEST | NLM_F_CREATE | NLM_F_EXCL | NLM_F_ACK)
        : (NLM_F_REQUEST | NLM_F_ACK);
    req.nlh.nlmsg_seq = seq;

    req.frh.family = rule.family;
    req.frh.action = FR_ACT_TO_TBL;
    req.frh.table = (rule.tableId <= 255U) ? static_cast<uint8_t>(rule.tableId) : RT_TABLE_UNSPEC;
    if (rule.invert) {
        req.frh.flags |= FIB_RULE_INVERT;
    }

    if (rule.tableId > 255U) {
        addAttr(&req.nlh, sizeof(req), FRA_TABLE, &rule.tableId, sizeof(rule.tableId));
    }
    if (rule.priority > 0) {
        addAttr(&req.nlh, sizeof(req), FRA_PRIORITY, &rule.priority, sizeof(rule.priority));
    }
    if (rule.fwmark.has_value()) {
        const uint32_t mark = *rule.fwmark;
        addAttr(&req.nlh, sizeof(req), FRA_FWMARK, &mark, sizeof(mark));
        const uint32_t mask = rule.fwmask.value_or(kFwmarkMask);
        addAttr(&req.nlh, sizeof(req), FRA_FWMASK, &mask, sizeof(mask));
    }
    if (rule.suppressPrefixLen.has_value()) {
        const uint32_t sup = *rule.suppressPrefixLen;
        addAttr(&req.nlh, sizeof(req), FRA_SUPPRESS_PREFIXLEN, &sup, sizeof(sup));
    }
    if (rule.dstPrefix.has_value()) {
        req.frh.dst_len = static_cast<uint8_t>(rule.dstPrefix->prefixLength);
        const QByteArray dst = addressBytes(rule.dstPrefix->network, rule.dstPrefix->family);
        addAttr(&req.nlh, sizeof(req), FRA_DST, dst.constData(), static_cast<size_t>(dst.size()));
    }

    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    if (::sendto(m_nlFd, &req, req.nlh.nlmsg_len, 0,
                 reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0) {
        return std::unexpected(u"Netlink FIB rule syscall failed: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(errno))));
    }

    return readNetlinkAck(m_nlFd, seq, nlmsgType == RTM_DELRULE);
}

std::expected<void, QString> NetlinkRouteManager::installRouteTracked(const InstalledRoute& route) {
    if (auto res = sendRouteChange(RTM_NEWROUTE, route); !res) {
        return res;
    }
    m_installedRoutes.append(route);
    return {};
}

std::expected<void, QString> NetlinkRouteManager::installRuleTracked(const InstalledRule& rule) {
    if (auto res = sendRuleChange(RTM_NEWRULE, rule); !res) {
        return res;
    }
    m_installedRules.append(rule);
    return {};
}

std::expected<void, QString> NetlinkRouteManager::setupPolicyRouting(const PolicyRoutingConfig& config) {
    // Ensure clean state when reconfiguring split tunneling live
    rollbackAllRoutes();

    // 1. Discover real physical gateway (skipping amn0 / wg / tun) and populate Bypass Table 200
    const auto physV4 = physicalDefaultGateway(net::IpFamily::IPv4);
    const auto physV6 = physicalDefaultGateway(net::IpFamily::IPv6);

    if (physV4) {
        relaxStrictRpFilter(physV4->ifName);
        InstalledRoute def4;
        def4.prefix = *net::parsePrefix(u"0.0.0.0/0"_s);
        def4.gateway = physV4->gateway;
        def4.ifIndex = physV4->ifIndex;
        def4.tableId = kBypassTableId;
        if (auto r = installRouteTracked(def4); !r) {
            return std::unexpected(u"Failed to install IPv4 bypass table route: %1"_s.arg(r.error()));
        }
        log::info(u"Route"_s, u"Bypass table %1 -> via %2 dev %3"_s
                                  .arg(kBypassTableId)
                                  .arg(physV4->gateway.toString(), physV4->ifName));
    }

    if (physV6) {
        InstalledRoute def6;
        def6.prefix = *net::parsePrefix(u"::/0"_s);
        def6.gateway = physV6->gateway;
        def6.ifIndex = physV6->ifIndex;
        def6.tableId = kBypassTableId;
        (void)installRouteTracked(def6);
    }

    // 2. Populate Tunnel Table 51820 with Tunnel AllowedIPs
    bool hasIpv4Default = false;
    bool hasIpv6Default = false;
    for (const QString& cidr : config.tunnelAllowedCidrs) {
        auto parsed = net::parsePrefix(cidr);
        if (!parsed) {
            continue;
        }
        if (parsed->isDefaultRoute()) {
            if (parsed->family == net::IpFamily::IPv4) hasIpv4Default = true;
            if (parsed->family == net::IpFamily::IPv6) hasIpv6Default = true;
        }
        InstalledRoute r;
        r.prefix = *parsed;
        r.ifIndex = config.tunnelIfIndex;
        r.tableId = kTunnelTableId;
        if (auto res = installRouteTracked(r); !res) {
            return std::unexpected(u"Failed to add tunnel route %1 to table %2: %3"_s
                                       .arg(cidr)
                                       .arg(kTunnelTableId)
                                       .arg(res.error()));
        }
    }

    // Prevent dual-stack IPv6 leaks for tunneled traffic when tunnel is IPv4-only
    if (hasIpv4Default && !hasIpv6Default && config.blockIpv6Leaks) {
        InstalledRoute dropV6;
        dropV6.prefix = *net::parsePrefix(u"::/0"_s);
        dropV6.tableId = kTunnelTableId;
        dropV6.routeType = RTN_UNREACHABLE;
        (void)installRouteTracked(dropV6);
    }

    // 3. Install FIB policy rules per address family with lower-16-bit fwmask (0x0000ffff)
    auto installFamilyRules = [&](uint8_t fam) -> std::expected<void, QString> {
        const net::IpFamily ipFam = (fam == AF_INET) ? net::IpFamily::IPv4 : net::IpFamily::IPv6;
        const bool hasPhys = (fam == AF_INET) ? physV4.has_value() : physV6.has_value();

        // Prio 90: Keep local LAN/connected subnets (/2../32) from main while suppressing /0 and /1
        // Installed BEFORE app bypass/tunnel rules so LAN access works for both VPN and split apps.
        if (config.bypassLan) {
            InstalledRule localMain;
            localMain.family = fam;
            localMain.priority = 90;
            localMain.tableId = RT_TABLE_MAIN;
            localMain.suppressPrefixLen = 1;
            if (auto r = installRuleTracked(localMain); !r) return r;
        }

        // Prio 100 (ExcludeListed): Bypassed apps (cgroup v2 -> nftables mark 0x4c54) -> Bypass Table 200
        if (hasPhys && config.mode == ipc::SplitTunnelMode::ExcludeListed && config.hasAppRules) {
            InstalledRule appBypassRule;
            appBypassRule.family = fam;
            appBypassRule.priority = 100;
            appBypassRule.tableId = kBypassTableId;
            appBypassRule.fwmark = kAppBypassMark;
            appBypassRule.fwmask = kFwmarkMask;
            if (auto r = installRuleTracked(appBypassRule); !r) return r;
        }

        // Prio 105 (IncludeOnly): Included apps (cgroup v2 -> nftables mark 0x4c55) -> Tunnel Table 51820
        if (config.mode == ipc::SplitTunnelMode::IncludeOnly && config.hasAppRules) {
            InstalledRule appTunnelRule;
            appTunnelRule.family = fam;
            appTunnelRule.priority = 105;
            appTunnelRule.tableId = kTunnelTableId;
            appTunnelRule.fwmark = kAppTunnelMark;
            appTunnelRule.fwmask = kFwmarkMask;
            if (auto r = installRuleTracked(appTunnelRule); !r) return r;
        }

        if (hasPhys) {
            // Prio 110: amneziawg-go encrypted UDP transport (fwmark 0xca6c) -> Physical Bypass Table 200
            InstalledRule transportRule;
            transportRule.family = fam;
            transportRule.priority = 110;
            transportRule.tableId = kBypassTableId;
            transportRule.fwmark = kTunnelTransportMark;
            transportRule.fwmask = kFwmarkMask;
            if (auto r = installRuleTracked(transportRule); !r) return r;

            // Prio 120: Explicit excluded CIDRs (server endpoint + ExcludeListed CIDRs/domains) -> Bypass Table 200
            for (const QString& excl : config.excludedCidrs) {
                auto p = net::parsePrefix(excl);
                if (!p || p->family != ipFam) continue;
                InstalledRule exclRule;
                exclRule.family = fam;
                exclRule.priority = 120;
                exclRule.tableId = kBypassTableId;
                exclRule.dstPrefix = *p;
                (void)installRuleTracked(exclRule);
            }
        }

        if (config.mode == ipc::SplitTunnelMode::IncludeOnly) {
            // Prio 130 (IncludeOnly): Explicitly included CIDRs/domains -> Tunnel Table 51820
            // Everything else falls through to RT_TABLE_MAIN (direct physical NIC).
            for (const QString& incl : config.includedCidrs) {
                auto p = net::parsePrefix(incl);
                if (!p || p->family != ipFam) continue;
                InstalledRule inclRule;
                inclRule.family = fam;
                inclRule.priority = 130;
                inclRule.tableId = kTunnelTableId;
                inclRule.dstPrefix = *p;
                (void)installRuleTracked(inclRule);
            }
            return {};
        }

        // Prio 150 (AllTraffic & ExcludeListed): All remaining non-transport traffic -> Tunnel Table 51820
        InstalledRule tunRule;
        tunRule.family = fam;
        tunRule.priority = 150;
        tunRule.tableId = kTunnelTableId;
        tunRule.fwmark = kTunnelTransportMark;
        tunRule.fwmask = kFwmarkMask;
        tunRule.invert = true;
        return installRuleTracked(tunRule);
    };

    if (auto r4 = installFamilyRules(AF_INET); !r4) {
        return std::unexpected(u"IPv4 policy routing setup failed: %1"_s.arg(r4.error()));
    }
    if (hasIpv6Default || config.blockIpv6Leaks) {
        (void)installFamilyRules(AF_INET6);
    }

    const QString modeName = (config.mode == ipc::SplitTunnelMode::IncludeOnly)
        ? u"include-only"_s
        : (config.mode == ipc::SplitTunnelMode::ExcludeListed ? u"exclude-listed"_s : u"all-traffic"_s);
    log::info(u"Route"_s, u"Policy routing active (mode=%1, table %2, %3 rules, %4 routes)"_s
                              .arg(modeName)
                              .arg(kTunnelTableId)
                              .arg(m_installedRules.size())
                              .arg(m_installedRoutes.size()));
    return {};
}

std::expected<void, QString> NetlinkRouteManager::addExclusionRoute(const net::IpPrefix& prefix) {
    auto gw = physicalDefaultGateway(prefix.family);
    if (!gw) {
        return std::unexpected(gw.error());
    }

    InstalledRoute route;
    route.prefix = prefix;
    route.gateway = gw->gateway;
    route.ifIndex = gw->ifIndex;
    route.priority = 0;
    route.tableId = RT_TABLE_MAIN;
    return installRouteTracked(route);
}

std::expected<void, QString> NetlinkRouteManager::addTunnelRoute(const net::IpPrefix& prefix, int ifIndex) {
    if (prefix.isDefaultRoute()) {
        const auto [lo, hi] = prefix.splitHalves();
        if (auto r1 = addTunnelRoute(lo, ifIndex); !r1) {
            return r1;
        }
        return addTunnelRoute(hi, ifIndex);
    }

    InstalledRoute route;
    route.prefix = prefix;
    route.ifIndex = ifIndex;
    route.priority = 1;
    route.tableId = RT_TABLE_MAIN;
    return installRouteTracked(route);
}

void NetlinkRouteManager::rollbackAllRoutes() {
    for (qsizetype i = m_installedRules.size() - 1; i >= 0; --i) {
        (void)sendRuleChange(RTM_DELRULE, m_installedRules[i]);
    }
    m_installedRules.clear();

    for (qsizetype i = m_installedRoutes.size() - 1; i >= 0; --i) {
        (void)sendRouteChange(RTM_DELROUTE, m_installedRoutes[i]);
    }
    m_installedRoutes.clear();
}

} // namespace lethe::daemon
