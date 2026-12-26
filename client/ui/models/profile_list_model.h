#pragma once

#include "client/core/managers/profile_manager.h"

#include <QAbstractListModel>
#include <QList>
#include <QString>

namespace lethe::ui {

class ProfileListModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY filterChanged)
    Q_PROPERTY(bool favoritesOnly READ favoritesOnly WRITE setFavoritesOnly NOTIFY filterChanged)
    Q_PROPERTY(bool sortByPing READ sortByPing WRITE setSortByPing NOTIFY sortByPingChanged)

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        NameRole,
        EndpointRole,
        GroupRole,
        VersionTagRole,
        FavoriteRole,
        FailoverRole,
        PingMsRole,
        TotalRxRole,
        TotalTxRole,
        AssignedIpRole,
        ActiveRole,
        SelectedRole,
        MtuRole,
        HasPskRole,
        HasHpkRole,
        ValidRole,
    };

    explicit ProfileListModel(core::ProfileManager* manager, QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int totalCount() const;
    QString searchQuery() const { return m_searchQuery; }
    void setSearchQuery(const QString& query);

    bool filteringEnabled() const { return m_filteringEnabled; }
    void setFilteringEnabled(bool enabled);

    bool favoritesOnly() const { return m_favoritesOnly; }
    void setFavoritesOnly(bool favOnly);

    bool sortByPing() const { return m_sortByPing; }
    void setSortByPing(bool enabled);

    void setActiveProfileId(const QString& id);
    void setSelectedProfileId(const QString& id);
    Q_INVOKABLE void sortByLatency();

signals:
    void countChanged();
    void filterChanged();
    void sortByPingChanged();

private slots:
    void rebuild();
    void onProfilePingChanged(const QString& id, int pingMs);
    void onProfileTransferUpdated(const QString& id, quint64 rx, quint64 tx);

private:
    struct RowItem {
        core::TunnelProfile profile;
        QString endpoint;
        QString versionTag;
        QString assignedIp;
        bool hasPsk = false;
        bool hasHpk = false;
        bool isValid = false;
    };

    int findRowById(const QString& id) const;
    bool rowLessThan(const RowItem& a, const RowItem& b) const;

    core::ProfileManager* m_manager = nullptr;
    QList<RowItem> m_rows;
    bool m_filteringEnabled = true;
    QString m_searchQuery;
    bool m_favoritesOnly = false;
    bool m_sortByPing = false;
    QString m_activeId;
    QString m_selectedId;
};

} // namespace lethe::ui
