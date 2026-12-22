#pragma once

#include "common/logging/logger.h"

#include <QAbstractListModel>
#include <QVector>

namespace lethe::ui {

class LogListModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int minLevel READ minLevel WRITE setMinLevel NOTIFY filterChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY filterChanged)
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY pausedChanged)

public:
    enum Roles {
        TimestampRole = Qt::UserRole + 1,
        LevelRole,
        LevelIndexRole,
        ComponentRole,
        MessageRole,
    };

    explicit LogListModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int minLevel() const { return m_minLevel; }
    void setMinLevel(int level);

    QString searchQuery() const { return m_searchQuery; }
    void setSearchQuery(const QString& query);

    bool paused() const { return m_paused; }
    void setPaused(bool paused);

    Q_INVOKABLE void clear();

signals:
    void countChanged();
    void filterChanged();
    void pausedChanged();

private slots:
    void onLogEntryAdded(const lethe::log::Entry& entry);

private:
    bool matches(const log::Entry& entry) const;
    void rebuild();

    QVector<log::Entry> m_visible;
    int m_minLevel = 0;
    QString m_searchQuery;
    bool m_paused = false;
};

} // namespace lethe::ui
