#include "client/ui/models/log_list_model.h"

#include <QDateTime>

#include <algorithm>

namespace lethe::ui {

using namespace Qt::StringLiterals;

LogListModel::LogRow LogListModel::makeLogRow(const log::Entry& entry) {
    return LogRow{
        entry,
        QDateTime::fromMSecsSinceEpoch(entry.timestampMs).toString(u"HH:mm:ss.zzz"_s),
    };
}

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
    const auto& row = m_visible[index.row()];
    switch (role) {
    case TimestampRole:
        return row.formattedTimestamp;
    case LevelRole:
        return log::levelToString(row.entry.level);
    case LevelIndexRole:
        return static_cast<int>(row.entry.level);
    case ComponentRole:
        return row.entry.component;
    case MessageRole:
        return row.entry.message;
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
    m_trimmedQuery = query.trimmed();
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
    for (const auto& entry : log::Logger::instance().recentEntries()) {
        m_lastSeenSeq = std::max(m_lastSeenSeq, entry.seq);
    }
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
    if (!m_trimmedQuery.isEmpty()) {
        return entry.message.contains(m_trimmedQuery, Qt::CaseInsensitive)
            || entry.component.contains(m_trimmedQuery, Qt::CaseInsensitive);
    }
    return true;
}

void LogListModel::onLogEntryAdded(const log::Entry& entry) {
    if (entry.seq > 0 && entry.seq <= m_lastSeenSeq) {
        return;
    }
    if (m_paused) {
        return;
    }
    m_lastSeenSeq = std::max(m_lastSeenSeq, entry.seq);
    if (!matches(entry)) {
        return;
    }

    constexpr int kMaxVisibleLogs = 4000;
    constexpr int kEvictBatch = 500;
    if (m_visible.size() >= kMaxVisibleLogs) {
        const int removeCount = std::min(kEvictBatch, static_cast<int>(m_visible.size()));
        beginRemoveRows({}, 0, removeCount - 1);
        m_visible.remove(0, removeCount);
        endRemoveRows();
    }
    const int row = static_cast<int>(m_visible.size());
    beginInsertRows({}, row, row);
    m_visible.append(makeLogRow(entry));
    endInsertRows();
    emit countChanged();
}

void LogListModel::rebuild() {
    beginResetModel();
    m_visible.clear();
    const auto entries = log::Logger::instance().recentEntries();
    m_visible.reserve(entries.size());
    for (const auto& entry : entries) {
        m_lastSeenSeq = std::max(m_lastSeenSeq, entry.seq);
        if (matches(entry)) {
            m_visible.append(makeLogRow(entry));
        }
    }
    endResetModel();
    emit countChanged();
}

} // namespace lethe::ui
