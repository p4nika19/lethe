#include "client/ui/models/profile_list_model.h"

#include <algorithm>

namespace lethe::ui {

using namespace Qt::StringLiterals;

ProfileListModel::ProfileListModel(core::ProfileManager* manager, QObject* parent)
    : QAbstractListModel(parent), m_manager(manager) {
    if (m_manager) {
        connect(m_manager, &core::ProfileManager::profilesChanged, this, &ProfileListModel::rebuild);
        connect(m_manager, &core::ProfileManager::profilePingChanged, this, &ProfileListModel::onProfilePingChanged);
    }
    rebuild();
}

int ProfileListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_filtered.size());
}

int ProfileListModel::totalCount() const {
    return m_manager ? static_cast<int>(m_manager->profiles().size()) : 0;
}

QVariant ProfileListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_filtered.size()) {
        return {};
    }
    const auto& p = m_filtered[index.row()];
    switch (role) {
    case IdRole:
        return p.id;
    case NameRole:
        return p.config.name;
    case EndpointRole:
        return p.config.peer.endpointString();
    case GroupRole:
        return p.group;
    case VersionTagRole:
        return protocol::versionToTag(p.config.detectVersion());
    case FavoriteRole:
        return p.favorite;
    case FailoverRole:
        return p.failoverMember;
    case PingMsRole:
        return p.lastPingMs;
    case TotalRxRole:
        return static_cast<qulonglong>(p.totalRxBytes);
    case TotalTxRole:
        return static_cast<qulonglong>(p.totalTxBytes);
    case AssignedIpRole:
        return p.config.iface.addresses.value(0);
    case ActiveRole:
        return !m_activeId.isEmpty() && p.id == m_activeId;
    case SelectedRole:
        return !m_selectedId.isEmpty() && p.id == m_selectedId;
    case MtuRole:
        return p.config.iface.mtu;
    case HasPskRole:
        return !p.config.peer.presharedKey.trimmed().isEmpty();
    case HasHpkRole:
        return !p.config.iface.obfuscation.headerProtectionKey.trimmed().isEmpty();
    case ValidRole:
        return p.config.validate().valid;
    default:
        return {};
    }
}

QHash<int, QByteArray> ProfileListModel::roleNames() const {
    return {
        {IdRole, "profileId"},
        {NameRole, "name"},
        {EndpointRole, "endpoint"},
        {GroupRole, "group"},
        {VersionTagRole, "versionTag"},
        {FavoriteRole, "favorite"},
        {FailoverRole, "failover"},
        {PingMsRole, "pingMs"},
        {TotalRxRole, "totalRx"},
        {TotalTxRole, "totalTx"},
        {AssignedIpRole, "assignedIp"},
        {ActiveRole, "isActive"},
        {SelectedRole, "isSelected"},
        {MtuRole, "mtu"},
        {HasPskRole, "hasPsk"},
        {HasHpkRole, "hasHpk"},
        {ValidRole, "isValid"},
    };
}

void ProfileListModel::setSearchQuery(const QString& query) {
    if (m_searchQuery == query) {
        return;
    }
    m_searchQuery = query;
    emit filterChanged();
    rebuild();
}

void ProfileListModel::setFavoritesOnly(bool favOnly) {
    if (m_favoritesOnly == favOnly) {
        return;
    }
    m_favoritesOnly = favOnly;
    emit filterChanged();
    rebuild();
}

void ProfileListModel::setActiveProfileId(const QString& id) {
    if (m_activeId == id) {
        return;
    }
    m_activeId = id;
    if (!m_filtered.isEmpty()) {
        emit dataChanged(index(0), index(static_cast<int>(m_filtered.size()) - 1), {ActiveRole});
    }
}

void ProfileListModel::setSelectedProfileId(const QString& id) {
    if (m_selectedId == id) {
        return;
    }
    m_selectedId = id;
    if (!m_filtered.isEmpty()) {
        emit dataChanged(index(0), index(static_cast<int>(m_filtered.size()) - 1), {SelectedRole});
    }
}

void ProfileListModel::sortByLatency() {
    m_sortByPing = true;
    rebuild();
}

void ProfileListModel::onProfilePingChanged(const QString& id, int pingMs) {
    for (int i = 0; i < m_filtered.size(); ++i) {
        if (m_filtered[i].id == id) {
            m_filtered[i].lastPingMs = pingMs;
            const QModelIndex idx = index(i);
            emit dataChanged(idx, idx, {PingMsRole});
            return;
        }
    }
}

void ProfileListModel::rebuild() {
    beginResetModel();
    m_filtered.clear();

    if (m_manager) {
        const QString q = m_searchQuery.trimmed().toLower();
        for (const auto& p : m_manager->profiles()) {
            if (m_favoritesOnly && !p.favorite) {
                continue;
            }
            if (!q.isEmpty()) {
                const bool match = p.config.name.toLower().contains(q)
                    || p.config.peer.endpointHost.toLower().contains(q)
                    || p.group.toLower().contains(q)
                    || protocol::versionToTag(p.config.detectVersion()).toLower().contains(q);
                if (!match) {
                    continue;
                }
            }
            m_filtered.append(p);
        }

        std::stable_sort(m_filtered.begin(), m_filtered.end(),
                         [this](const core::TunnelProfile& a, const core::TunnelProfile& b) {
                             if (m_sortByPing) {
                                 auto pingRank = [](int ms) {
                                     if (ms >= 0) return ms;
                                     if (ms == core::kPingInProgress) return 999997;
                                     if (ms == core::kPingUnknown) return 999998;
                                     return 999999; // unreachable last
                                 };
                                 const int pa = pingRank(a.lastPingMs);
                                 const int pb = pingRank(b.lastPingMs);
                                 if (pa != pb) {
                                     return pa < pb;
                                 }
                             }
                             if (a.favorite != b.favorite) {
                                 return a.favorite > b.favorite;
                             }
                             return a.config.name.compare(b.config.name, Qt::CaseInsensitive) < 0;
                         });
    }

    endResetModel();
    emit countChanged();
}

} // namespace lethe::ui
