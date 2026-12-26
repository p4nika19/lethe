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
#include <limits>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

namespace {

template <size_t Capacity>
struct NetlinkPacket {
    alignas(nlmsghdr) std::array<uint8_t, Capacity> bytes{};

    nlmsghdr* header() { return reinterpret_cast<nlmsghdr*>(bytes.data()); }
    const nlmsghdr* header() const { return reinterpret_cast<const nlmsghdr*>(bytes.data()); }

    template <typename Payload>
    Payload* payload() {
        return reinterpret_cast<Payload*>(bytes.data() + NLMSG_HDRLEN);
    }

    bool addAttr(uint16_t type, const void* data, size_t dataLen) {
        const size_t rtaLen = RTA_LENGTH(dataLen);
        if (rtaLen > std::numeric_limits<uint16_t>::max()) {
            return false;
        }
        auto* nlh = header();
        const size_t offset = NLMSG_ALIGN(nlh->nlmsg_len);
        const size_t alignedLen = RTA_ALIGN(rtaLen);
        if (offset + alignedLen > Capacity) {
            return false;
        }
        auto* rta = reinterpret_cast<rtattr*>(bytes.data() + offset);
        rta->rta_type = type;
        rta->rta_len = static_cast<uint16_t>(rtaLen);
        if (dataLen > 0) {
            std::memcpy(bytes.data() + offset + RTA_LENGTH(0), data, dataLen);
        }
        nlh->nlmsg_len = static_cast<uint32_t>(offset + alignedLen);
        return true;
    }
};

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

bool isInterfaceUp(const QString& ifName) {
    if (ifName.isEmpty()) {
        return false;
    }
    const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return true;
    }
    ifreq ifr{};
    const QByteArray nameBytes = ifName.toLatin1();
    std::strncpy(ifr.ifr_name, nameBytes.constData(), IFNAMSIZ - 1);
    const bool ok = (::ioctl(fd, SIOCGIFFLAGS, &ifr) == 0);
    ::close(fd);
    return !ok || ((static_cast<unsigned short>(ifr.ifr_flags) & IFF_UP) != 0);
}

bool isVirtualTunnelName(const QString& ifName) {
    return ifName.startsWith(u"amn"_s) || ifName.startsWith(u"lethe"_s)
        || ifName.startsWith(u"wg"_s) || ifName.startsWith(u"tun"_s)
        || ifName.startsWith(u"tap"_s) || ifName == u"lo"_s;
}

// Returns true if newly created/deleted, false if already existed (EEXIST) or already absent (ESRCH/ENOENT)
std::expected<bool, QString> readNetlinkAck(int fd, uint32_t expectedSeq, bool isDelete = false) {
    std::array<char, 8192> buf{};
    while (true) {
        sockaddr_nl src{};
        socklen_t srcLen = sizeof(src);
        ssize_t n = ::recvfrom(
            fd, buf.data(), buf.size(), 0, reinterpret_cast<sockaddr*>(&src), &srcLen);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(
                u"Netlink recv failed: %1"_s.arg(QString::fromLocal8Bit(std::strerror(errno))));
        }
        if (n == 0) {
            return std::unexpected(u"Netlink socket closed unexpectedly (EOF)"_s);
        }
        if (src.nl_pid != 0) {
            continue; // Ignore non-kernel netlink datagrams
        }
        for (auto* nlh = reinterpret_cast<nlmsghdr*>(buf.data());
             NLMSG_OK(nlh, static_cast<size_t>(n));
             nlh = NLMSG_NEXT(nlh, n)) {
            if (nlh->nlmsg_seq != expectedSeq) {
                continue;
            }
            if (nlh->nlmsg_type == NLMSG_ERROR) {
                if (nlh->nlmsg_len < NLMSG_LENGTH(sizeof(nlmsgerr))) {
                    return std::unexpected(u"Truncated NLMSG_ERROR from kernel"_s);
                }
                const auto* err = reinterpret_cast<const nlmsgerr*>(NLMSG_DATA(nlh));
                if (err->error == 0) {
                    return true;
                }
                if (!isDelete && err->error == -EEXIST) {
                    return false;
                }
                if (isDelete && (err->error == -ESRCH || err->error == -ENOENT)) {
                    return false;
                }
                return std::unexpected(
                    u"Netlink operation failed: %1"_s.arg(QString::fromLocal8Bit(std::strerror(-err->error))));
            }
            if (nlh->nlmsg_type == NLMSG_DONE) {
                return true;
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

QString sysctlIfaceName(const QString& ifName) {
    QString s = ifName;
    // Linux procfs maps dots in VLAN interface names (e.g. eth0.100) to slashes
    s.replace(u'.', u'/');
    return s;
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

void NetlinkRouteManager::saveAndWriteSysctl(const QString& path, const QByteArray& value) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QByteArray cur = f.readAll().trimmed();
    f.close();
    if (cur == value.trimmed()) {
        return;
    }
    if (!m_savedSysctls.contains(path)) {
        m_savedSysctls.insert(path, cur + '\n');
    }
    writeSysctlValue(path, value);
}

void NetlinkRouteManager::relaxStrictRpFilter(const QString& ifName) {
    if (ifName.isEmpty() || ifName.contains(u'/')) {
        return;
    }
    const QString path = u"/proc/sys/net/ipv4/conf/%1/rp_filter"_s.arg(sysctlIfaceName(ifName));
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        const QByteArray cur = f.readAll().trimmed();
        f.close();
        // Strict rp_filter=1 drops asymmetric split-tunnel replies; relax to loose (2) and restore on rollback
        if (cur == "1") {
            saveAndWriteSysctl(path, "2\n");
        }
    }
}

void NetlinkRouteManager::restoreSavedSysctls() {
    for (auto it = m_savedSysctls.cbegin(); it != m_savedSysctls.cend(); ++it) {
        writeSysctlValue(it.key(), it.value());
    }
    m_savedSysctls.clear();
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
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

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

    NetlinkPacket<512> req;
    const uint32_t seq = m_seq++;
    auto* nlh = req.header();
    nlh->nlmsg_len = NLMSG_LENGTH(sizeof(ifaddrmsg));
    nlh->nlmsg_type = RTM_NEWADDR;
    nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_CREATE | NLM_F_REPLACE | NLM_F_ACK;
    nlh->nlmsg_seq = seq;

    auto* ifa = req.payload<ifaddrmsg>();
    ifa->ifa_family = (prefix.family == net::IpFamily::IPv4) ? AF_INET : AF_INET6;
    ifa->ifa_prefixlen = static_cast<uint8_t>(prefix.prefixLength);
    ifa->ifa_index = static_cast<uint32_t>(ifIndex);
    ifa->ifa_scope = RT_SCOPE_UNIVERSE;

    const QByteArray raw = addressBytes(prefix.network, prefix.family);
    if (!req.addAttr(IFA_LOCAL, raw.constData(), static_cast<size_t>(raw.size()))
        || !req.addAttr(IFA_ADDRESS, raw.constData(), static_cast<size_t>(raw.size()))) {
        return std::unexpected(u"Netlink buffer overflow building RTM_NEWADDR"_s);
    }

    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    if (::sendto(m_nlFd, req.bytes.data(), nlh->nlmsg_len, 0,
                 reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0) {
        return std::unexpected(u"Failed to send RTM_NEWADDR: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(errno))));
    }

    auto ack = readNetlinkAck(m_nlFd, seq);
    if (!ack) {
        return std::unexpected(ack.error());
    }
    return {};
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

    const unsigned short flags = static_cast<unsigned short>(ifr.ifr_flags) | static_cast<unsigned short>(IFF_UP);
    ifr.ifr_flags = static_cast<short>(flags);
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

        if (auto res = addInterfaceAddress(*ifIdx, assignPrefix); !res) {
            return std::unexpected(u"Failed to assign %1 to %2: %3"_s.arg(entry, ifName, res.error()));
        }
    }

    if (auto res = setLinkMtuAndUp(ifName, mtu); !res) {
        return std::unexpected(res.error());
    }

    relaxStrictRpFilter(ifName);
    saveAndWriteSysctl(u"/proc/sys/net/ipv4/conf/all/src_valid_mark"_s, "1\n");

    log::info(u"Route"_s, u"Interface %1 configured (MTU %2, %3 address(es))"_s
                              .arg(ifName)
                              .arg(mtu)
                              .arg(cidrAddresses.size()));
    return {};
}

std::expected<PhysicalGateway, QString> NetlinkRouteManager::physicalDefaultGateway(
    net::IpFamily family,
    int excludeIfIndex) const {
    if (auto ok = ensureSocket(); !ok) {
        return std::unexpected(ok.error());
    }

    NetlinkPacket<128> req;
    const uint32_t seq = m_seq++;
    auto* nlh = req.header();
    nlh->nlmsg_len = NLMSG_LENGTH(sizeof(rtmsg));
    nlh->nlmsg_type = RTM_GETROUTE;
    nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    nlh->nlmsg_seq = seq;

    auto* rtm = req.payload<rtmsg>();
    rtm->rtm_family = (family == net::IpFamily::IPv4) ? AF_INET : AF_INET6;
    rtm->rtm_table = RT_TABLE_MAIN;

    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    if (::sendto(m_nlFd, req.bytes.data(), nlh->nlmsg_len, 0,
                 reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0) {
        return std::unexpected(u"Failed to query default gateway via netlink"_s);
    }

    PhysicalGateway best;
    bool found = false;
    uint32_t bestPriority = 0xFFFFFFFFU;
    std::array<char, 32768> buf{};
    bool done = false;

    while (!done) {
        sockaddr_nl src{};
        socklen_t srcLen = sizeof(src);
        ssize_t n = ::recvfrom(
            m_nlFd, buf.data(), buf.size(), 0, reinterpret_cast<sockaddr*>(&src), &srcLen);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(u"Netlink gateway dump recv failed: %1"_s.arg(
                QString::fromLocal8Bit(std::strerror(errno))));
        }
        if (n == 0) {
            break;
        }
        if (src.nl_pid != 0) {
            continue;
        }
        for (auto* msg = reinterpret_cast<nlmsghdr*>(buf.data());
             NLMSG_OK(msg, static_cast<size_t>(n));
             msg = NLMSG_NEXT(msg, n)) {
            if (msg->nlmsg_seq != seq) {
                continue;
            }
            if (msg->nlmsg_type == NLMSG_DONE) {
                done = true;
                break;
            }
            if (msg->nlmsg_type == NLMSG_ERROR) {
                done = true;
                break;
            }
            if (msg->nlmsg_type != RTM_NEWROUTE) {
                continue;
            }
            const auto* rm = reinterpret_cast<const rtmsg*>(NLMSG_DATA(msg));
            if (rm->rtm_table != RT_TABLE_MAIN || rm->rtm_dst_len != 0 || rm->rtm_type != RTN_UNICAST) {
                continue;
            }
            if ((rm->rtm_flags & RTNH_F_LINKDOWN) != 0) {
                continue;
            }

            QHostAddress gw;
            int oif = 0;
            uint32_t priority = 0;
            int attrLen = static_cast<int>(RTM_PAYLOAD(msg));
            for (const auto* rta = RTM_RTA(rm); RTA_OK(rta, attrLen); rta = RTA_NEXT(rta, attrLen)) {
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

            if (oif <= 0 || (excludeIfIndex > 0 && oif == excludeIfIndex)) {
                continue;
            }
            const QString ifName = ifIndexToName(oif);
            if (ifName.isEmpty() || isVirtualTunnelName(ifName) || !isInterfaceUp(ifName)) {
                continue;
            }
            // Support both gateway routes AND gateway-less point-to-point/PPPoE/WWAN default routes
            if (!found || priority < bestPriority || (priority == bestPriority && !gw.isNull() && best.gateway.isNull())) {
                found = true;
                bestPriority = priority;
                best.gateway = gw;
                best.ifIndex = oif;
                best.ifName = ifName;
            }
        }
    }

    if (!found) {
        return std::unexpected(u"No physical default gateway found in RT_TABLE_MAIN"_s);
    }
    return best;
}

std::expected<bool, QString> NetlinkRouteManager::sendRouteChange(
    uint16_t nlmsgType,
    const InstalledRoute& route) {
    if (auto ok = ensureSocket(); !ok) {
        return std::unexpected(ok.error());
    }

    NetlinkPacket<512> req;
    const uint32_t seq = m_seq++;
    auto* nlh = req.header();
    nlh->nlmsg_len = NLMSG_LENGTH(sizeof(rtmsg));
    nlh->nlmsg_type = nlmsgType;
    nlh->nlmsg_flags = (nlmsgType == RTM_NEWROUTE)
        ? (NLM_F_REQUEST | NLM_F_CREATE | NLM_F_REPLACE | NLM_F_ACK)
        : (NLM_F_REQUEST | NLM_F_ACK);
    nlh->nlmsg_seq = seq;

    auto* rtm = req.payload<rtmsg>();
    rtm->rtm_family = (route.prefix.family == net::IpFamily::IPv4) ? AF_INET : AF_INET6;
    rtm->rtm_dst_len = static_cast<uint8_t>(route.prefix.prefixLength);
    rtm->rtm_table = (route.tableId <= 255U) ? static_cast<uint8_t>(route.tableId) : RT_TABLE_UNSPEC;
    rtm->rtm_protocol = RTPROT_BOOT;
    rtm->rtm_scope = (route.routeType == RTN_UNREACHABLE)
        ? RT_SCOPE_UNIVERSE
        : (route.gateway.has_value() ? RT_SCOPE_UNIVERSE : RT_SCOPE_LINK);
    rtm->rtm_type = route.routeType;

    bool attrOk = true;
    if (route.tableId > 255U) {
        attrOk &= req.addAttr(RTA_TABLE, &route.tableId, sizeof(route.tableId));
    }
    if (route.prefix.prefixLength > 0) {
        const QByteArray dst = addressBytes(route.prefix.network, route.prefix.family);
        attrOk &= req.addAttr(RTA_DST, dst.constData(), static_cast<size_t>(dst.size()));
    }
    if (route.gateway.has_value() && !route.gateway->isNull()) {
        const QByteArray gw = addressBytes(*route.gateway, route.prefix.family);
        attrOk &= req.addAttr(RTA_GATEWAY, gw.constData(), static_cast<size_t>(gw.size()));
    }
    if (route.ifIndex > 0) {
        const uint32_t oif = static_cast<uint32_t>(route.ifIndex);
        attrOk &= req.addAttr(RTA_OIF, &oif, sizeof(oif));
    }
    if (route.priority > 0) {
        attrOk &= req.addAttr(RTA_PRIORITY, &route.priority, sizeof(route.priority));
    }
    if (!attrOk) {
        return std::unexpected(u"Netlink buffer overflow building route message"_s);
    }

    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    if (::sendto(m_nlFd, req.bytes.data(), nlh->nlmsg_len, 0,
                 reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0) {
        return std::unexpected(u"Netlink route syscall failed: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(errno))));
    }

    return readNetlinkAck(m_nlFd, seq, nlmsgType == RTM_DELROUTE);
}

std::expected<bool, QString> NetlinkRouteManager::sendRuleChange(
    uint16_t nlmsgType,
    const InstalledRule& rule) {
    if (auto ok = ensureSocket(); !ok) {
        return std::unexpected(ok.error());
    }

    NetlinkPacket<512> req;
    const uint32_t seq = m_seq++;
    auto* nlh = req.header();
    nlh->nlmsg_len = NLMSG_LENGTH(sizeof(fib_rule_hdr));
    nlh->nlmsg_type = nlmsgType;
    nlh->nlmsg_flags = (nlmsgType == RTM_NEWRULE)
        ? (NLM_F_REQUEST | NLM_F_CREATE | NLM_F_EXCL | NLM_F_ACK)
        : (NLM_F_REQUEST | NLM_F_ACK);
    nlh->nlmsg_seq = seq;

    auto* frh = req.payload<fib_rule_hdr>();
    frh->family = rule.family;
    frh->action = FR_ACT_TO_TBL;
    frh->table = (rule.tableId <= 255U) ? static_cast<uint8_t>(rule.tableId) : RT_TABLE_UNSPEC;
    if (rule.invert) {
        frh->flags |= FIB_RULE_INVERT;
    }

    bool attrOk = true;
    if (rule.tableId > 255U) {
        attrOk &= req.addAttr(FRA_TABLE, &rule.tableId, sizeof(rule.tableId));
    }
    if (rule.priority > 0) {
        attrOk &= req.addAttr(FRA_PRIORITY, &rule.priority, sizeof(rule.priority));
    }
    if (rule.fwmark.has_value()) {
        const uint32_t mark = *rule.fwmark;
        attrOk &= req.addAttr(FRA_FWMARK, &mark, sizeof(mark));
        const uint32_t mask = rule.fwmask.value_or(kFwmarkMask);
        attrOk &= req.addAttr(FRA_FWMASK, &mask, sizeof(mask));
    }
    if (rule.suppressPrefixLen.has_value()) {
        const uint32_t sup = *rule.suppressPrefixLen;
        attrOk &= req.addAttr(FRA_SUPPRESS_PREFIXLEN, &sup, sizeof(sup));
    }
    if (rule.dstPrefix.has_value()) {
        frh->dst_len = static_cast<uint8_t>(rule.dstPrefix->prefixLength);
        const QByteArray dst = addressBytes(rule.dstPrefix->network, rule.dstPrefix->family);
        attrOk &= req.addAttr(FRA_DST, dst.constData(), static_cast<size_t>(dst.size()));
    }
    if (!attrOk) {
        return std::unexpected(u"Netlink buffer overflow building FIB rule message"_s);
    }

    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    if (::sendto(m_nlFd, req.bytes.data(), nlh->nlmsg_len, 0,
                 reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0) {
        return std::unexpected(u"Netlink FIB rule syscall failed: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(errno))));
    }

    return readNetlinkAck(m_nlFd, seq, nlmsgType == RTM_DELRULE);
}

std::expected<void, QString> NetlinkRouteManager::installRouteTracked(const InstalledRoute& route) {
    auto res = sendRouteChange(RTM_NEWROUTE, route);
    if (!res) {
        return std::unexpected(res.error());
    }
    if (*res) {
        m_installedRoutes.append(route);
    }
    return {};
}

std::expected<void, QString> NetlinkRouteManager::installRuleTracked(const InstalledRule& rule) {
    auto res = sendRuleChange(RTM_NEWRULE, rule);
    if (!res) {
        return std::unexpected(res.error());
    }
    if (*res) {
        m_installedRules.append(rule);
    }
    return {};
}

std::expected<void, QString> NetlinkRouteManager::setupPolicyRouting(const PolicyRoutingConfig& config) {
    // Ensure clean state when reconfiguring split tunneling live (preserve interface sysctls until full rollback)
    for (qsizetype i = m_installedRules.size() - 1; i >= 0; --i) {
        (void)sendRuleChange(RTM_DELRULE, m_installedRules[i]);
    }
    m_installedRules.clear();
    for (qsizetype i = m_installedRoutes.size() - 1; i >= 0; --i) {
        (void)sendRouteChange(RTM_DELROUTE, m_installedRoutes[i]);
    }
    m_installedRoutes.clear();

    auto failAndRollback = [&](const QString& err) -> std::expected<void, QString> {
        rollbackAllRoutes();
        return std::unexpected(err);
    };

    // 1. Discover real physical gateway (skipping tunnel & down interfaces) and populate Bypass Table 200
    const auto physV4 = physicalDefaultGateway(net::IpFamily::IPv4, config.tunnelIfIndex);
    const auto physV6 = physicalDefaultGateway(net::IpFamily::IPv6, config.tunnelIfIndex);

    if (physV4) {
        relaxStrictRpFilter(physV4->ifName);
        InstalledRoute def4;
        def4.prefix = *net::parsePrefix(u"0.0.0.0/0"_s);
        if (!physV4->gateway.isNull()) {
            def4.gateway = physV4->gateway;
        }
        def4.ifIndex = physV4->ifIndex;
        def4.tableId = kBypassTableId;
        if (auto r = installRouteTracked(def4); !r) {
            return failAndRollback(u"Failed to install IPv4 bypass table route: %1"_s.arg(r.error()));
        }
        log::info(u"Route"_s, u"Bypass table %1 -> %2 dev %3"_s
                                  .arg(kBypassTableId)
                                  .arg(physV4->gateway.isNull() ? u"on-link"_s : (u"via "_s + physV4->gateway.toString()),
                                       physV4->ifName));
    }

    if (physV6) {
        InstalledRoute def6;
        def6.prefix = *net::parsePrefix(u"::/0"_s);
        if (!physV6->gateway.isNull()) {
            def6.gateway = physV6->gateway;
        }
        def6.ifIndex = physV6->ifIndex;
        def6.tableId = kBypassTableId;
        if (auto r6 = installRouteTracked(def6); !r6) {
            log::warning(u"Route"_s, u"IPv6 bypass route warning: %1"_s.arg(r6.error()));
        }
    }

    // In IncludeOnly app-split mode, enable route_localnet on tunnel so DNAT from 127.0.0.53 -> tunnel DNS works
    if (config.mode == ipc::SplitTunnelMode::IncludeOnly && config.hasAppRules && !config.tunnelIfName.isEmpty()) {
        saveAndWriteSysctl(
            u"/proc/sys/net/ipv4/conf/%1/route_localnet"_s.arg(sysctlIfaceName(config.tunnelIfName)), "1\n");
    }

    // 2. Populate Tunnel Table 51820 with Tunnel AllowedIPs (skip IPv6 if tunnel has no IPv6 address!)
    bool hasIpv4Default = false;
    bool hasIpv6Default = false;
    QList<net::IpPrefix> parsedAllowed;
    for (const QString& cidr : config.tunnelAllowedCidrs) {
        if (auto parsed = net::parsePrefix(cidr)) {
            if (parsed->family == net::IpFamily::IPv6 && !config.tunnelHasIpv6) {
                continue;
            }
            parsedAllowed.append(*parsed);
        }
    }
    for (const auto& parsed : net::mergePrefixes(parsedAllowed)) {
        if (parsed.isDefaultRoute()) {
            if (parsed.family == net::IpFamily::IPv4) hasIpv4Default = true;
            if (parsed.family == net::IpFamily::IPv6) hasIpv6Default = true;
        }
        InstalledRoute r;
        r.prefix = parsed;
        r.ifIndex = config.tunnelIfIndex;
        r.tableId = kTunnelTableId;
        if (auto res = installRouteTracked(r); !res) {
            return failAndRollback(u"Failed to add tunnel route %1 to table %2: %3"_s
                                       .arg(parsed.toString())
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
        if (auto r = installRouteTracked(dropV6); !r) {
            log::warning(u"Route"_s, u"IPv6 leak-block unreachable route warning: %1"_s.arg(r.error()));
        }
    }

    // 3. Install FIB policy rules per address family with lower-16-bit fwmask (0x0000ffff)
    auto installFamilyRules = [&](uint8_t fam) -> std::expected<void, QString> {
        const net::IpFamily ipFam = (fam == AF_INET) ? net::IpFamily::IPv4 : net::IpFamily::IPv6;
        const bool hasPhys = (fam == AF_INET) ? physV4.has_value() : physV6.has_value();

        // Prio 90: Keep local LAN/connected subnets (/2../32) from main while suppressing /0 and /1
        if (config.bypassLan) {
            InstalledRule localMain;
            localMain.family = fam;
            localMain.priority = 90;
            localMain.tableId = RT_TABLE_MAIN;
            localMain.suppressPrefixLen = 1;
            if (auto r = installRuleTracked(localMain); !r) return r;
        }

        // Prio 100 (ExcludeListed): Bypassed apps (mark 0x4c54) -> Bypass Table 200
        if (hasPhys && config.mode == ipc::SplitTunnelMode::ExcludeListed && config.hasAppRules) {
            InstalledRule appBypassRule;
            appBypassRule.family = fam;
            appBypassRule.priority = 100;
            appBypassRule.tableId = kBypassTableId;
            appBypassRule.fwmark = kAppBypassMark;
            appBypassRule.fwmask = kFwmarkMask;
            if (auto r = installRuleTracked(appBypassRule); !r) return r;
        }

        // Prio 105 (IncludeOnly): Included apps (mark 0x4c55) -> Tunnel Table 51820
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
            QList<net::IpPrefix> exclPrefixes;
            for (const QString& excl : config.excludedCidrs) {
                if (auto p = net::parsePrefix(excl); p && p->family == ipFam && !p->isDefaultRoute()) {
                    exclPrefixes.append(*p);
                }
            }
            for (const auto& p : net::mergePrefixes(exclPrefixes)) {
                InstalledRule exclRule;
                exclRule.family = fam;
                exclRule.priority = 120;
                exclRule.tableId = kBypassTableId;
                exclRule.dstPrefix = p;
                if (auto r = installRuleTracked(exclRule); !r) {
                    log::warning(u"Route"_s, u"Excluded CIDR rule %1 warning: %2"_s.arg(p.toString(), r.error()));
                }
            }
        }

        if (config.mode == ipc::SplitTunnelMode::IncludeOnly) {
            // Prio 130 (IncludeOnly): Explicitly included CIDRs/domains -> Tunnel Table 51820
            QList<net::IpPrefix> inclPrefixes;
            for (const QString& incl : config.includedCidrs) {
                if (auto p = net::parsePrefix(incl); p && p->family == ipFam && !p->isDefaultRoute()) {
                    inclPrefixes.append(*p);
                }
            }
            for (const auto& p : net::mergePrefixes(inclPrefixes)) {
                InstalledRule inclRule;
                inclRule.family = fam;
                inclRule.priority = 130;
                inclRule.tableId = kTunnelTableId;
                inclRule.dstPrefix = p;
                if (auto r = installRuleTracked(inclRule); !r) {
                    log::warning(u"Route"_s, u"Included CIDR rule %1 warning: %2"_s.arg(p.toString(), r.error()));
                }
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
        return failAndRollback(u"IPv4 policy routing setup failed: %1"_s.arg(r4.error()));
    }
    if (hasIpv6Default || config.blockIpv6Leaks) {
        if (auto r6 = installFamilyRules(AF_INET6); !r6) {
            log::warning(u"Route"_s, u"IPv6 policy routing warning: %1"_s.arg(r6.error()));
        }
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

void NetlinkRouteManager::cleanupStaleLetheRouting() {
    if (!ensureSocket()) {
        return;
    }

    auto flushRulesForFamily = [&](uint8_t fam) {
        NetlinkPacket<128> req;
        const uint32_t seq = m_seq++;
        auto* nlh = req.header();
        nlh->nlmsg_len = NLMSG_LENGTH(sizeof(fib_rule_hdr));
        nlh->nlmsg_type = RTM_GETRULE;
        nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
        nlh->nlmsg_seq = seq;
        req.payload<fib_rule_hdr>()->family = fam;

        sockaddr_nl kernel{};
        kernel.nl_family = AF_NETLINK;
        if (::sendto(m_nlFd, req.bytes.data(), nlh->nlmsg_len, 0,
                     reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0) {
            return;
        }

        QList<InstalledRule> stale;
        std::array<char, 32768> buf{};
        bool done = false;
        while (!done) {
            sockaddr_nl src{};
            socklen_t srcLen = sizeof(src);
            ssize_t n = ::recvfrom(m_nlFd, buf.data(), buf.size(), 0, reinterpret_cast<sockaddr*>(&src), &srcLen);
            if (n < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (n == 0) break;
            if (src.nl_pid != 0) continue;
            for (auto* msg = reinterpret_cast<nlmsghdr*>(buf.data());
                 NLMSG_OK(msg, static_cast<size_t>(n));
                 msg = NLMSG_NEXT(msg, n)) {
                if (msg->nlmsg_seq != seq) continue;
                if (msg->nlmsg_type == NLMSG_DONE || msg->nlmsg_type == NLMSG_ERROR) {
                    done = true;
                    break;
                }
                if (msg->nlmsg_type != RTM_NEWRULE) continue;
                const auto* frh = reinterpret_cast<const fib_rule_hdr*>(NLMSG_DATA(msg));
                uint32_t tableId = frh->table;
                uint32_t prio = 0;
                std::optional<uint32_t> fwmark;
                std::optional<uint32_t> fwmask;
                std::optional<uint32_t> suppress;
                std::optional<net::IpPrefix> dst;

                int attrLen = static_cast<int>(msg->nlmsg_len - NLMSG_LENGTH(sizeof(fib_rule_hdr)));
                const auto* rta = reinterpret_cast<const rtattr*>(
                    reinterpret_cast<const char*>(frh) + NLMSG_ALIGN(sizeof(fib_rule_hdr)));
                for (; RTA_OK(rta, attrLen); rta = RTA_NEXT(rta, attrLen)) {
                    if (rta->rta_type == FRA_TABLE && RTA_PAYLOAD(rta) == 4) {
                        std::memcpy(&tableId, RTA_DATA(rta), 4);
                    } else if (rta->rta_type == FRA_PRIORITY && RTA_PAYLOAD(rta) == 4) {
                        std::memcpy(&prio, RTA_DATA(rta), 4);
                    } else if (rta->rta_type == FRA_FWMARK && RTA_PAYLOAD(rta) == 4) {
                        uint32_t v = 0;
                        std::memcpy(&v, RTA_DATA(rta), 4);
                        fwmark = v;
                    } else if (rta->rta_type == FRA_FWMASK && RTA_PAYLOAD(rta) == 4) {
                        uint32_t v = 0;
                        std::memcpy(&v, RTA_DATA(rta), 4);
                        fwmask = v;
                    } else if (rta->rta_type == FRA_SUPPRESS_PREFIXLEN && RTA_PAYLOAD(rta) == 4) {
                        uint32_t v = 0;
                        std::memcpy(&v, RTA_DATA(rta), 4);
                        suppress = v;
                    } else if (rta->rta_type == FRA_DST) {
                        net::IpPrefix p;
                        p.prefixLength = frh->dst_len;
                        if (fam == AF_INET && RTA_PAYLOAD(rta) == 4) {
                            uint32_t v4 = 0;
                            std::memcpy(&v4, RTA_DATA(rta), 4);
                            p.family = net::IpFamily::IPv4;
                            p.network = QHostAddress(ntohl(v4));
                            dst = p;
                        } else if (fam == AF_INET6 && RTA_PAYLOAD(rta) == 16) {
                            Q_IPV6ADDR v6{};
                            std::memcpy(v6.c, RTA_DATA(rta), 16);
                            p.family = net::IpFamily::IPv6;
                            p.network = QHostAddress(v6);
                            dst = p;
                        }
                    }
                }

                const bool isLetheTable = (tableId == kBypassTableId || tableId == kTunnelTableId);
                const bool isLetheSuppress = (tableId == RT_TABLE_MAIN && prio == 90 && suppress.value_or(0) == 1);
                if (isLetheTable || isLetheSuppress) {
                    InstalledRule ir;
                    ir.family = fam;
                    ir.priority = prio;
                    ir.tableId = tableId;
                    ir.fwmark = fwmark;
                    ir.fwmask = fwmask;
                    ir.invert = (frh->flags & FIB_RULE_INVERT) != 0;
                    ir.suppressPrefixLen = suppress;
                    ir.dstPrefix = dst;
                    stale.append(ir);
                }
            }
        }
        for (const auto& rule : stale) {
            (void)sendRuleChange(RTM_DELRULE, rule);
        }
    };

    auto flushRoutesForFamily = [&](uint8_t fam) {
        NetlinkPacket<128> req;
        const uint32_t seq = m_seq++;
        auto* nlh = req.header();
        nlh->nlmsg_len = NLMSG_LENGTH(sizeof(rtmsg));
        nlh->nlmsg_type = RTM_GETROUTE;
        nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
        nlh->nlmsg_seq = seq;
        req.payload<rtmsg>()->rtm_family = fam;

        sockaddr_nl kernel{};
        kernel.nl_family = AF_NETLINK;
        if (::sendto(m_nlFd, req.bytes.data(), nlh->nlmsg_len, 0,
                     reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) < 0) {
            return;
        }

        QList<InstalledRoute> stale;
        std::array<char, 32768> buf{};
        bool done = false;
        while (!done) {
            sockaddr_nl src{};
            socklen_t srcLen = sizeof(src);
            ssize_t n = ::recvfrom(m_nlFd, buf.data(), buf.size(), 0, reinterpret_cast<sockaddr*>(&src), &srcLen);
            if (n < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (n == 0) break;
            if (src.nl_pid != 0) continue;
            for (auto* msg = reinterpret_cast<nlmsghdr*>(buf.data());
                 NLMSG_OK(msg, static_cast<size_t>(n));
                 msg = NLMSG_NEXT(msg, n)) {
                if (msg->nlmsg_seq != seq) continue;
                if (msg->nlmsg_type == NLMSG_DONE || msg->nlmsg_type == NLMSG_ERROR) {
                    done = true;
                    break;
                }
                if (msg->nlmsg_type != RTM_NEWROUTE) continue;
                const auto* rm = reinterpret_cast<const rtmsg*>(NLMSG_DATA(msg));
                uint32_t tableId = rm->rtm_table;
                InstalledRoute ir;
                ir.prefix.family = (fam == AF_INET) ? net::IpFamily::IPv4 : net::IpFamily::IPv6;
                ir.prefix.prefixLength = rm->rtm_dst_len;
                ir.routeType = rm->rtm_type;

                int attrLen = static_cast<int>(RTM_PAYLOAD(msg));
                for (const auto* rta = RTM_RTA(rm); RTA_OK(rta, attrLen); rta = RTA_NEXT(rta, attrLen)) {
                    if (rta->rta_type == RTA_TABLE && RTA_PAYLOAD(rta) == 4) {
                        std::memcpy(&tableId, RTA_DATA(rta), 4);
                    } else if (rta->rta_type == RTA_OIF && RTA_PAYLOAD(rta) == 4) {
                        std::memcpy(&ir.ifIndex, RTA_DATA(rta), 4);
                    } else if (rta->rta_type == RTA_PRIORITY && RTA_PAYLOAD(rta) == 4) {
                        std::memcpy(&ir.priority, RTA_DATA(rta), 4);
                    } else if (rta->rta_type == RTA_DST) {
                        if (fam == AF_INET && RTA_PAYLOAD(rta) == 4) {
                            uint32_t v4 = 0;
                            std::memcpy(&v4, RTA_DATA(rta), 4);
                            ir.prefix.network = QHostAddress(ntohl(v4));
                        } else if (fam == AF_INET6 && RTA_PAYLOAD(rta) == 16) {
                            Q_IPV6ADDR v6{};
                            std::memcpy(v6.c, RTA_DATA(rta), 16);
                            ir.prefix.network = QHostAddress(v6);
                        }
                    } else if (rta->rta_type == RTA_GATEWAY) {
                        if (fam == AF_INET && RTA_PAYLOAD(rta) == 4) {
                            uint32_t v4 = 0;
                            std::memcpy(&v4, RTA_DATA(rta), 4);
                            ir.gateway = QHostAddress(ntohl(v4));
                        } else if (fam == AF_INET6 && RTA_PAYLOAD(rta) == 16) {
                            Q_IPV6ADDR v6{};
                            std::memcpy(v6.c, RTA_DATA(rta), 16);
                            ir.gateway = QHostAddress(v6);
                        }
                    }
                }
                if (tableId == kBypassTableId || tableId == kTunnelTableId) {
                    ir.tableId = tableId;
                    stale.append(ir);
                }
            }
        }
        for (const auto& route : stale) {
            (void)sendRouteChange(RTM_DELROUTE, route);
        }
    };

    flushRulesForFamily(AF_INET);
    flushRulesForFamily(AF_INET6);
    flushRoutesForFamily(AF_INET);
    flushRoutesForFamily(AF_INET6);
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

    restoreSavedSysctls();
}

} // namespace lethe::daemon
