#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <expected>

namespace lethe::daemon {

class DnsManager {
public:
    DnsManager() = default;
    ~DnsManager();

    static bool isSystemdResolvedAvailable();
    static void recoverStaleBackup();

    std::expected<void, QString> applyDns(int ifIndex, const QStringList& dnsServers, bool allowIpv6 = true);
    std::expected<void, QString> restoreDns();
    void flushDnsCache();

private:
    struct SavedDomain {
        QString domain;
        bool routingOnly = false;
    };

    std::expected<void, QString> applyResolvConfFallback(const QStringList& dnsServers);
    std::expected<void, QString> restoreResolvConfFallback();

    int m_activeIfIndex = 0;
    bool m_usedResolvConfFallback = false;
    QMap<int, QList<SavedDomain>> m_savedOtherLinkDomains;
};

} // namespace lethe::daemon
