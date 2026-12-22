#include "client/ui/models/log_list_model.h"

#include <QDateTime>

namespace lethe::ui {

LogListModel::LogListModel(QObject* parent) : QAbstractListModel(parent) {
    connect(&log::Logger::instance(), &log::Logger::entryAdded,
            this, &LogListModel::onLogEntryAdded, Qt::QueuedConnection);
    rebuild();
}

int LogListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_visible.size());
}

QVariant LogListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_visible.size()) {
        return {};
    }
    const auto& e = m_visible[index.row()];
    switch (role) {
    case TimestampRole:
        return QDateTime::fromMSecsSinceEpoch(e.timestampMs).toString(QStringLiteral("HH:mm:ss.zzz"));
    case LevelRole:
        return log::levelToString(e.level);
    case LevelIndexRole:
        return static_cast<int>(e.level);
    case ComponentRole:
        return e.component;
    case MessageRole:
        return e.message;
    default:
        return {};
    }
}

QHash<int, QByteArray> LogListModel::roleNames() const {
    return {
        {TimestampRole, "timestamp"},
        {LevelRole, "level"},
        {LevelIndexRole, "levelIndex"},
        {ComponentRole, "component"},
        {MessageRole, "message"},
    };
}

void LogListModel::setMinLevel(int level) {
    if (m_minLevel == level) {
        return;
    }
    m_minLevel = level;
    emit filterChanged();
    rebuild();
}

void LogListModel::setSearchQuery(const QString& query) {
    if (m_searchQuery == query) {
        return;
    }
    m_searchQuery = query;
    emit filterChanged();
    rebuild();
}

void LogListModel::setPaused(bool paused) {
    if (m_paused == paused) {
        return;
    }
    m_paused = paused;
    emit pausedChanged();
    if (!m_paused) {
        rebuild();
    }
}

void LogListModel::clear() {
    log::Logger::instance().clear();
    beginResetModel();
    m_visible.clear();
    endResetModel();
    emit countChanged();
}

bool LogListModel::matches(const log::Entry& entry) const {
    if (static_cast<int>(entry.level) < m_minLevel) {
        return false;
    }
    const QString q = m_searchQuery.trimmed().toLower();
    if (!q.isEmpty()) {
        return entry.message.toLower().contains(q) || entry.component.toLower().contains(q);
    }
    return true;
}

void LogListModel::onLogEntryAdded(const log::Entry& entry) {
    if (m_paused || !matches(entry)) {
        return;
    }
    constexpr int kMaxVisibleLogs = 4000;
    if (m_visible.size() >= kMaxVisibleLogs) {
        beginRemoveRows({}, 0, 0);
        m_visible.removeFirst();
        endRemoveRows();
    }
    const int row = static_cast<int>(m_visible.size());
    beginInsertRows({}, row, row);
    m_visible.append(entry);
    endInsertRows();
    emit countChanged();
}

void LogListModel::rebuild() {
    beginResetModel();
    m_visible.clear();
    for (const auto& entry : log::Logger::instance().recentEntries()) {
        if (matches(entry)) {
            m_visible.append(entry);
        }
    }
    endResetModel();
    emit countChanged();
}

} // namespace lethe::ui
