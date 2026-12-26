#include "daemon/network/dns_manager.h"

#include "common/logging/logger.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusVariant>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>

#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

struct ResolvedDnsEntry {
    int family = AF_INET;
    QByteArray address;
};

struct ResolvedDomainEntry {
    QString domain;
    bool routingOnly = false;
};

struct ResolvedLinkDomainEntry {
    int ifIndex = 0;
    QString domain;
    bool routingOnly = false;
};

} // namespace lethe::daemon

Q_DECLARE_METATYPE(lethe::daemon::ResolvedDnsEntry)
Q_DECLARE_METATYPE(QList<lethe::daemon::ResolvedDnsEntry>)
Q_DECLARE_METATYPE(lethe::daemon::ResolvedDomainEntry)
Q_DECLARE_METATYPE(QList<lethe::daemon::ResolvedDomainEntry>)
Q_DECLARE_METATYPE(lethe::daemon::ResolvedLinkDomainEntry)
Q_DECLARE_METATYPE(QList<lethe::daemon::ResolvedLinkDomainEntry>)

namespace lethe::daemon {

QDBusArgument& operator<<(QDBusArgument& arg, const ResolvedDnsEntry& v) {
    arg.beginStructure();
    arg << v.family << v.address;
    arg.endStructure();
    return arg;
}

const QDBusArgument& operator>>(const QDBusArgument& arg, ResolvedDnsEntry& v) {
    arg.beginStructure();
    arg >> v.family >> v.address;
    arg.endStructure();
    return arg;
}

QDBusArgument& operator<<(QDBusArgument& arg, const ResolvedDomainEntry& v) {
    arg.beginStructure();
    arg << v.domain << v.routingOnly;
    arg.endStructure();
    return arg;
}

const QDBusArgument& operator>>(const QDBusArgument& arg, ResolvedDomainEntry& v) {
    arg.beginStructure();
    arg >> v.domain >> v.routingOnly;
    arg.endStructure();
    return arg;
}

QDBusArgument& operator<<(QDBusArgument& arg, const ResolvedLinkDomainEntry& v) {
    arg.beginStructure();
    arg << v.ifIndex << v.domain << v.routingOnly;
    arg.endStructure();
    return arg;
}

const QDBusArgument& operator>>(const QDBusArgument& arg, ResolvedLinkDomainEntry& v) {
    arg.beginStructure();
    arg >> v.ifIndex >> v.domain >> v.routingOnly;
    arg.endStructure();
    return arg;
}

namespace {

constexpr auto kResolveService = "org.freedesktop.resolve1";
constexpr auto kResolvePath = "/org/freedesktop/resolve1";
constexpr auto kResolveManagerIface = "org.freedesktop.resolve1.Manager";
constexpr auto kResolvConfPath = "/etc/resolv.conf";
constexpr auto kResolvBackupPath = "/run/lethed/resolv.conf.bak";
constexpr auto kSymlinkBackupPrefix = "LETHE_SYMLINK:";

void registerDbusTypes() {
    static const bool registered = [] {
        qDBusRegisterMetaType<ResolvedDnsEntry>();
        qDBusRegisterMetaType<QList<ResolvedDnsEntry>>();
        qDBusRegisterMetaType<ResolvedDomainEntry>();
        qDBusRegisterMetaType<QList<ResolvedDomainEntry>>();
        qDBusRegisterMetaType<ResolvedLinkDomainEntry>();
        qDBusRegisterMetaType<QList<ResolvedLinkDomainEntry>>();
        return true;
    }();
    Q_UNUSED(registered);
}

QDBusMessage callResolvedMethod(const QString& method, const QVariantList& args = {}) {
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QString::fromLatin1(kResolveService),
        QString::fromLatin1(kResolvePath),
        QString::fromLatin1(kResolveManagerIface),
        method);
    if (!args.isEmpty()) {
        msg.setArguments(args);
    }
    return QDBusConnection::systemBus().call(msg, QDBus::Block, 3000);
}

std::expected<void, QString> atomicWriteFile(const char* targetPath, const QByteArray& content, mode_t mode) {
    const QFileInfo fi(QString::fromLatin1(targetPath));
    QByteArray tmpl = QFile::encodeName(fi.absolutePath() + u"/.lethe-resolv.XXXXXX"_s);
    const int fd = ::mkstemp(tmpl.data());
    if (fd < 0) {
        return std::unexpected(u"Failed to create temp resolv.conf: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(errno))));
    }
    (void)::fchmod(fd, mode);

    qsizetype written = 0;
    while (written < content.size()) {
        const ssize_t n = ::write(fd, content.constData() + written,
                                  static_cast<size_t>(content.size() - written));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            const int err = errno;
            ::close(fd);
            ::unlink(tmpl.constData());
            return std::unexpected(u"Failed writing temp resolv.conf: %1"_s.arg(
                QString::fromLocal8Bit(std::strerror(err))));
        }
        written += n;
    }
    (void)::fsync(fd);
    ::close(fd);

    if (::rename(tmpl.constData(), targetPath) != 0) {
        const int err = errno;
        ::unlink(tmpl.constData());
        return std::unexpected(u"Failed replacing %1: %2"_s.arg(
            QString::fromLatin1(targetPath), QString::fromLocal8Bit(std::strerror(err))));
    }
    return {};
}

std::expected<void, QString> atomicRestoreSymlink(const char* targetPath, const QByteArray& linkTarget) {
    const QFileInfo fi(QString::fromLatin1(targetPath));
    const QByteArray tmpLink = QFile::encodeName(
        fi.absolutePath() + u"/.lethe-resolv-link.%1"_s.arg(::getpid()));
    ::unlink(tmpLink.constData());
    if (::symlink(linkTarget.constData(), tmpLink.constData()) != 0) {
        return std::unexpected(u"Failed recreating resolv.conf symlink: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(errno))));
    }
    if (::rename(tmpLink.constData(), targetPath) != 0) {
        const int err = errno;
        ::unlink(tmpLink.constData());
        return std::unexpected(u"Failed restoring resolv.conf symlink: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(err))));
    }
    return {};
}

std::expected<void, QString> restoreResolvBackupFromDisk() {
    struct stat st {};
    if (::lstat(kResolvBackupPath, &st) != 0) {
        return {};
    }
    if (!S_ISREG(st.st_mode)) {
        return std::unexpected(u"Refusing to read non-regular resolv.conf backup"_s);
    }

    const int fd = ::open(kResolvBackupPath, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        return std::unexpected(u"Failed opening resolv.conf backup: %1"_s.arg(
            QString::fromLocal8Bit(std::strerror(errno))));
    }

    QByteArray origData;
    std::array<char, 4096> buf{};
    while (true) {
        const ssize_t n = ::read(fd, buf.data(), buf.size());
        if (n < 0) {
            if (errno == EINTR) continue;
            ::close(fd);
            return std::unexpected(u"Failed reading resolv.conf backup"_s);
        }
        if (n == 0) break;
        origData.append(buf.data(), static_cast<qsizetype>(n));
        if (origData.size() > 256 * 1024) {
            ::close(fd);
            return std::unexpected(u"resolv.conf backup exceeds safety size limit"_s);
        }
    }
    ::close(fd);

    std::expected<void, QString> res;
    if (origData.startsWith(kSymlinkBackupPrefix)) {
        const QByteArray linkTarget = origData.mid(static_cast<qsizetype>(std::strlen(kSymlinkBackupPrefix))).trimmed();
        res = atomicRestoreSymlink(kResolvConfPath, linkTarget);
    } else {
        res = atomicWriteFile(kResolvConfPath, origData, 0644);
    }
    if (!res) {
        return res;
    }

    ::unlink(kResolvBackupPath);
    log::info(u"DNS"_s, u"Restored original /etc/resolv.conf"_s);
    return {};
}

} // namespace

DnsManager::~DnsManager() {
    if (m_activeIfIndex > 0 || m_usedResolvConfFallback) {
        if (auto res = restoreDns(); !res) {
            log::warning(u"DNS"_s, u"DNS teardown warning: %1"_s.arg(res.error()));
        }
    }
}

bool DnsManager::isSystemdResolvedAvailable() {
    auto bus = QDBusConnection::systemBus();
    if (!bus.isConnected() || !bus.interface()) {
        return false;
    }
    return bus.interface()->isServiceRegistered(QString::fromLatin1(kResolveService));
}

void DnsManager::recoverStaleBackup() {
    if (QFileInfo::exists(QString::fromLatin1(kResolvBackupPath))) {
        if (auto res = restoreResolvBackupFromDisk(); !res) {
            log::warning(u"DNS"_s, u"Crash-recovery resolv.conf restore warning: %1"_s.arg(res.error()));
        }
    }
}

std::expected<void, QString> DnsManager::applyResolvConfFallback(const QStringList& dnsServers) {
    QStringList validIps;
    for (const QString& server : dnsServers) {
        QHostAddress ip;
        if (ip.setAddress(server.trimmed())) {
            validIps.append(ip.toString());
        }
    }
    if (validIps.isEmpty()) {
        return {};
    }

    const QString backupPath = QString::fromLatin1(kResolvBackupPath);
    QDir().mkpath(QFileInfo(backupPath).absolutePath());

    struct stat bakSt {};
    if (::lstat(kResolvBackupPath, &bakSt) != 0) {
        struct stat origSt {};
        if (::lstat(kResolvConfPath, &origSt) == 0) {
            QByteArray backupPayload;
            bool shouldSave = false;
            if (S_ISLNK(origSt.st_mode)) {
                std::array<char, 4096> linkBuf{};
                const ssize_t n = ::readlink(kResolvConfPath, linkBuf.data(), linkBuf.size() - 1);
                if (n > 0) {
                    backupPayload = QByteArray(kSymlinkBackupPrefix) + QByteArray(linkBuf.data(), static_cast<qsizetype>(n));
                    shouldSave = true;
                }
            } else if (S_ISREG(origSt.st_mode)) {
                QFile orig(QString::fromLatin1(kResolvConfPath));
                if (orig.open(QIODevice::ReadOnly)) {
                    const QByteArray origData = orig.readAll();
                    if (!origData.contains("# Generated by Lethe")) {
                        backupPayload = origData;
                        shouldSave = true;
                    }
                }
            }
            if (shouldSave) {
                const int bfd = ::open(kResolvBackupPath, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
                if (bfd >= 0) {
                    const ssize_t wn = ::write(bfd, backupPayload.constData(), static_cast<size_t>(backupPayload.size()));
                    (void)::fsync(bfd);
                    ::close(bfd);
                    if (wn != backupPayload.size()) {
                        ::unlink(kResolvBackupPath);
                        return std::unexpected(u"Failed to write /etc/resolv.conf backup"_s);
                    }
                }
            }
        }
    }

    QByteArray content = "# Generated by Lethe (AmneziaWG)\n";
    for (const QString& ip : validIps) {
        content += "nameserver " + ip.toLatin1() + "\n";
    }

    if (auto wr = atomicWriteFile(kResolvConfPath, content, 0644); !wr) {
        return wr;
    }

    m_usedResolvConfFallback = true;
    log::info(u"DNS"_s, u"Updated /etc/resolv.conf atomically with [%1]"_s.arg(validIps.join(u", "_s)));
    return {};
}

std::expected<void, QString> DnsManager::restoreResolvConfFallback() {
    auto res = restoreResolvBackupFromDisk();
    if (res) {
        m_usedResolvConfFallback = false;
    }
    return res;
}

std::expected<void, QString> DnsManager::applyDns(int ifIndex, const QStringList& dnsServers, bool allowIpv6) {
    if (dnsServers.isEmpty()) {
        return {};
    }

    QStringList filteredServers;
    for (const QString& server : dnsServers) {
        QHostAddress ip;
        if (!ip.setAddress(server.trimmed())) {
            continue;
        }
        if (!allowIpv6 && ip.protocol() == QAbstractSocket::IPv6Protocol) {
            continue;
        }
        filteredServers.append(ip.toString());
    }
    if (filteredServers.isEmpty()) {
        return {};
    }

    if (!isSystemdResolvedAvailable()) {
        return applyResolvConfFallback(filteredServers);
    }

    registerDbusTypes();

    QList<ResolvedDnsEntry> entries;
    entries.reserve(filteredServers.size());
    for (const QString& server : filteredServers) {
        QHostAddress ip(server);
        ResolvedDnsEntry entry;
        if (ip.protocol() == QAbstractSocket::IPv4Protocol) {
            entry.family = AF_INET;
            const uint32_t v4 = htonl(ip.toIPv4Address());
            entry.address = QByteArray(reinterpret_cast<const char*>(&v4), 4);
            entries.append(entry);
        } else if (ip.protocol() == QAbstractSocket::IPv6Protocol) {
            entry.family = AF_INET6;
            const Q_IPV6ADDR v6 = ip.toIPv6Address();
            entry.address = QByteArray(reinterpret_cast<const char*>(v6.c), 16);
            entries.append(entry);
        }
    }

    if (entries.isEmpty()) {
        return {};
    }

    const QDBusMessage setDnsReply = callResolvedMethod(
        u"SetLinkDNS"_s, {ifIndex, QVariant::fromValue(entries)});
    if (setDnsReply.type() == QDBusMessage::ErrorMessage) {
        log::warning(u"DNS"_s, u"SetLinkDNS failed (%1); falling back to /etc/resolv.conf"_s.arg(setDnsReply.errorMessage()));
        return applyResolvConfFallback(filteredServers);
    }

    // Track active link immediately so restoreDns() reverts even if a later D-Bus call fails
    m_activeIfIndex = ifIndex;

    const QDBusMessage setDefReply = callResolvedMethod(u"SetLinkDefaultRoute"_s, {ifIndex, true});
    if (setDefReply.type() == QDBusMessage::ErrorMessage) {
        log::warning(u"DNS"_s, u"SetLinkDefaultRoute warning: %1"_s.arg(setDefReply.errorMessage()));
    }

    // Query Domains property directly (zero XML Introspect overhead) and preserve already-saved links across re-apply
    QDBusMessage propMsg = QDBusMessage::createMethodCall(
        QString::fromLatin1(kResolveService),
        QString::fromLatin1(kResolvePath),
        u"org.freedesktop.DBus.Properties"_s,
        u"Get"_s);
    propMsg.setArguments({QString::fromLatin1(kResolveManagerIface), u"Domains"_s});
    const QDBusMessage domainsReply = QDBusConnection::systemBus().call(propMsg, QDBus::Block, 3000);
    if (domainsReply.type() == QDBusMessage::ReplyMessage && !domainsReply.arguments().isEmpty()) {
        const QVariant rawVar = domainsReply.arguments().first().value<QDBusVariant>().variant();
        const auto arg = rawVar.value<QDBusArgument>();
        QList<ResolvedLinkDomainEntry> allDomains;
        arg >> allDomains;

        QMap<int, QList<ResolvedDomainEntry>> byLink;
        for (const auto& item : allDomains) {
            if (item.ifIndex > 0 && item.ifIndex != ifIndex) {
                byLink[item.ifIndex].append({item.domain, item.routingOnly});
            }
        }

        for (auto it = byLink.cbegin(); it != byLink.cend(); ++it) {
            bool hasCatchAll = false;
            QList<ResolvedDomainEntry> filtered;
            QList<SavedDomain> saved;
            for (const auto& d : it.value()) {
                saved.append({d.domain, d.routingOnly});
                if (d.domain == u"."_s && d.routingOnly) {
                    hasCatchAll = true;
                } else {
                    filtered.append(d);
                }
            }
            if (hasCatchAll) {
                if (!m_savedOtherLinkDomains.contains(it.key())) {
                    m_savedOtherLinkDomains.insert(it.key(), saved);
                }
                (void)callResolvedMethod(u"SetLinkDomains"_s, {it.key(), QVariant::fromValue(filtered)});
            }
        }
    }

    const QList<ResolvedDomainEntry> catchAll = {{u"."_s, true}};
    const QDBusMessage setDomReply = callResolvedMethod(
        u"SetLinkDomains"_s, {ifIndex, QVariant::fromValue(catchAll)});
    if (setDomReply.type() == QDBusMessage::ErrorMessage) {
        (void)restoreDns();
        return std::unexpected(u"SetLinkDomains failed: %1"_s.arg(setDomReply.errorMessage()));
    }

    flushDnsCache();
    log::info(u"DNS"_s, u"Applied systemd-resolved DNS [%1] on link #%2"_s.arg(
        filteredServers.join(u", "_s)).arg(ifIndex));
    return {};
}

std::expected<void, QString> DnsManager::restoreDns() {
    QString firstError;
    if (m_usedResolvConfFallback) {
        if (auto res = restoreResolvConfFallback(); !res) {
            firstError = res.error();
        }
    }

    if (m_activeIfIndex > 0) {
        if (isSystemdResolvedAvailable()) {
            registerDbusTypes();
            for (auto it = m_savedOtherLinkDomains.cbegin(); it != m_savedOtherLinkDomains.cend(); ++it) {
                QList<ResolvedDomainEntry> restored;
                restored.reserve(it.value().size());
                for (const auto& d : it.value()) {
                    restored.append({d.domain, d.routingOnly});
                }
                const QDBusMessage r = callResolvedMethod(
                    u"SetLinkDomains"_s, {it.key(), QVariant::fromValue(restored)});
                if (r.type() == QDBusMessage::ErrorMessage) {
                    log::warning(u"DNS"_s, u"Failed restoring domains for link #%1: %2"_s
                                              .arg(it.key())
                                              .arg(r.errorMessage()));
                }
            }

            const QDBusMessage rev = callResolvedMethod(u"RevertLink"_s, {m_activeIfIndex});
            if (rev.type() == QDBusMessage::ErrorMessage) {
                log::warning(u"DNS"_s, u"RevertLink #%1 warning: %2"_s
                                          .arg(m_activeIfIndex)
                                          .arg(rev.errorMessage()));
            }
            flushDnsCache();
            log::info(u"DNS"_s, u"Restored DNS resolvers for link #%1"_s.arg(m_activeIfIndex));
        }
        m_activeIfIndex = 0;
        m_savedOtherLinkDomains.clear();
    }

    if (!firstError.isEmpty()) {
        return std::unexpected(firstError);
    }
    return {};
}

void DnsManager::flushDnsCache() {
    if (!isSystemdResolvedAvailable()) {
        return;
    }
    (void)callResolvedMethod(u"FlushCaches"_s);
}

} // namespace lethe::daemon
