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

    bool favoritesOnly() const { return m_favoritesOnly; }
    void setFavoritesOnly(bool favOnly);

    void setActiveProfileId(const QString& id);
    void setSelectedProfileId(const QString& id);
    Q_INVOKABLE void sortByLatency();

signals:
    void countChanged();
    void filterChanged();

private slots:
    void rebuild();
    void onProfilePingChanged(const QString& id, int pingMs);

private:
    core::ProfileManager* m_manager = nullptr;
    QList<core::TunnelProfile> m_filtered;
    QString m_searchQuery;
    bool m_favoritesOnly = false;
    bool m_sortByPing = false;
    QString m_activeId;
    QString m_selectedId;
};

} // namespace lethe::ui
