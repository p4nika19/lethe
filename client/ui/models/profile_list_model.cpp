#include "client/ui/models/profile_list_model.h"

#include <algorithm>

namespace lethe::ui {

using namespace Qt::StringLiterals;

namespace {

int pingRank(int ms) {
    if (ms >= 0) return ms;
    if (ms == core::kPingInProgress) return 999997;
    if (ms == core::kPingUnknown) return 999998;
    return 999999; // unreachable last
}

} // namespace

ProfileListModel::ProfileListModel(core::ProfileManager* manager, QObject* parent)
    : QAbstractListModel(parent), m_manager(manager) {
    if (m_manager) {
        connect(m_manager, &core::ProfileManager::profilesChanged, this, &ProfileListModel::rebuild);
        connect(m_manager, &core::ProfileManager::profilePingChanged,
                this, &ProfileListModel::onProfilePingChanged);
        connect(m_manager, &core::ProfileManager::profileTransferUpdated,
                this, &ProfileListModel::onProfileTransferUpdated);
    }
    rebuild();
}

int ProfileListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int ProfileListModel::totalCount() const {
    return m_manager ? static_cast<int>(m_manager->profiles().size()) : 0;
}

int ProfileListModel::findRowById(const QString& id) const {
    if (id.isEmpty()) {
        return -1;
    }
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].profile.id == id) {
            return i;
        }
    }
    return -1;
}

bool ProfileListModel::rowLessThan(const RowItem& a, const RowItem& b) const {
    if (m_sortByPing) {
        const int pa = pingRank(a.profile.lastPingMs);
        const int pb = pingRank(b.profile.lastPingMs);
        if (pa != pb) {
            return pa < pb;
        }
    }
    if (a.profile.favorite != b.profile.favorite) {
        return a.profile.favorite > b.profile.favorite;
    }
    return a.profile.config.name.compare(b.profile.config.name, Qt::CaseInsensitive) < 0;
}

QVariant ProfileListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) {
        return {};
    }
    const auto& row = m_rows[index.row()];
    const auto& p = row.profile;
    switch (role) {
    case IdRole:
        return p.id;
    case NameRole:
        return p.config.name;
    case EndpointRole:
        return row.endpoint;
    case GroupRole:
        return p.group;
    case VersionTagRole:
        return row.versionTag;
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
        return row.assignedIp;
    case ActiveRole:
        return !m_activeId.isEmpty() && p.id == m_activeId;
    case SelectedRole:
        return !m_selectedId.isEmpty() && p.id == m_selectedId;
    case MtuRole:
        return p.config.iface.mtu;
    case HasPskRole:
        return row.hasPsk;
    case HasHpkRole:
        return row.hasHpk;
    case ValidRole:
        return row.isValid;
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

void ProfileListModel::setFilteringEnabled(bool enabled) {
    if (m_filteringEnabled == enabled) {
        return;
    }
    m_filteringEnabled = enabled;
    rebuild();
}

void ProfileListModel::setSearchQuery(const QString& query) {
    if (m_searchQuery == query) {
        return;
    }
    m_searchQuery = query;
    emit filterChanged();
    if (m_filteringEnabled) {
        rebuild();
    }
}

void ProfileListModel::setFavoritesOnly(bool favOnly) {
    if (m_favoritesOnly == favOnly) {
        return;
    }
    m_favoritesOnly = favOnly;
    emit filterChanged();
    if (m_filteringEnabled) {
        rebuild();
    }
}

void ProfileListModel::setSortByPing(bool enabled) {
    if (m_sortByPing == enabled) {
        return;
    }
    m_sortByPing = enabled;
    emit sortByPingChanged();
    rebuild();
}

void ProfileListModel::setActiveProfileId(const QString& id) {
    if (m_activeId == id) {
        return;
    }
    const int oldRow = findRowById(m_activeId);
    const int newRow = findRowById(id);
    m_activeId = id;
    if (oldRow >= 0) {
        const QModelIndex idx = index(oldRow);
        emit dataChanged(idx, idx, {ActiveRole});
    }
    if (newRow >= 0 && newRow != oldRow) {
        const QModelIndex idx = index(newRow);
        emit dataChanged(idx, idx, {ActiveRole});
    }
}

void ProfileListModel::setSelectedProfileId(const QString& id) {
    if (m_selectedId == id) {
        return;
    }
    const int oldRow = findRowById(m_selectedId);
    const int newRow = findRowById(id);
    m_selectedId = id;
    if (oldRow >= 0) {
        const QModelIndex idx = index(oldRow);
        emit dataChanged(idx, idx, {SelectedRole});
    }
    if (newRow >= 0 && newRow != oldRow) {
        const QModelIndex idx = index(newRow);
        emit dataChanged(idx, idx, {SelectedRole});
    }
}

void ProfileListModel::sortByLatency() {
    setSortByPing(true);
}

void ProfileListModel::onProfilePingChanged(const QString& id, int pingMs) {
    const int oldRow = findRowById(id);
    if (oldRow < 0) {
        return;
    }
    m_rows[oldRow].profile.lastPingMs = pingMs;
    const QModelIndex idx = index(oldRow);
    emit dataChanged(idx, idx, {PingMsRole});

    if (m_sortByPing && m_rows.size() > 1) {
        int target = 0;
        const int n = static_cast<int>(m_rows.size());
        for (int j = 0; j < n; ++j) {
            if (j == oldRow) {
                continue;
            }
            if (rowLessThan(m_rows[j], m_rows[oldRow])) {
                ++target;
            } else if (!rowLessThan(m_rows[oldRow], m_rows[j]) && j < oldRow) {
                ++target;
            }
        }
        if (target != oldRow) {
            const int destRow = (target > oldRow) ? (target + 1) : target;
            beginMoveRows({}, oldRow, oldRow, {}, destRow);
            m_rows.move(oldRow, target);
            endMoveRows();
        }
    }
}

void ProfileListModel::onProfileTransferUpdated(const QString& id, quint64 rx, quint64 tx) {
    const int row = findRowById(id);
    if (row < 0) {
        return;
    }
    m_rows[row].profile.totalRxBytes = rx;
    m_rows[row].profile.totalTxBytes = tx;
    const QModelIndex idx = index(row);
    emit dataChanged(idx, idx, {TotalRxRole, TotalTxRole});
}

void ProfileListModel::rebuild() {
    beginResetModel();
    m_rows.clear();

    if (m_manager) {
        const QString q = m_filteringEnabled ? m_searchQuery.trimmed() : QString{};
        const auto& allProfiles = m_manager->profiles();
        m_rows.reserve(allProfiles.size());

        for (const auto& p : allProfiles) {
            if (m_filteringEnabled && m_favoritesOnly && !p.favorite) {
                continue;
            }
            const QString versionTag = protocol::versionToTag(p.config.detectVersion());
            if (!q.isEmpty()) {
                const bool match = p.config.name.contains(q, Qt::CaseInsensitive)
                    || p.config.peer.endpointHost.contains(q, Qt::CaseInsensitive)
                    || p.group.contains(q, Qt::CaseInsensitive)
                    || versionTag.contains(q, Qt::CaseInsensitive);
                if (!match) {
                    continue;
                }
            }

            RowItem item;
            item.profile = p;
            item.endpoint = p.config.peer.endpointString();
            item.versionTag = versionTag;
            item.assignedIp = p.config.iface.addresses.value(0);
            item.hasPsk = !p.config.peer.presharedKey.trimmed().isEmpty();
            item.hasHpk = !p.config.iface.obfuscation.headerProtectionKey.trimmed().isEmpty();
            item.isValid = p.config.validate().valid;
            m_rows.append(std::move(item));
        }

        std::stable_sort(m_rows.begin(), m_rows.end(),
                         [this](const RowItem& a, const RowItem& b) { return rowLessThan(a, b); });
    }

    endResetModel();
    emit countChanged();
}

} // namespace lethe::ui
