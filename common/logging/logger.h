#pragma once

#include <QDateTime>
#include <QFile>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QVector>

#include <atomic>

namespace lethe::log {

enum class Level {
    Debug = 0,
    Info = 1,
    Warning = 2,
    Error = 3,
};

struct Entry {
    quint64 seq = 0;
    qint64 timestampMs = 0;
    Level level = Level::Info;
    QString component;
    QString message;
};

QString levelToString(Level level);
QString redactSecrets(const QString& input);

class Logger final : public QObject {
    Q_OBJECT

public:
    static Logger& instance();

    void setLogFilePath(const QString& path);
    void setMinimumLevel(Level level);
    Level minimumLevel() const;

    void write(Level level, const QString& component, const QString& message);
    QVector<Entry> recentEntries() const;
    QString exportFormatted() const;
    void clear();

signals:
    void entryAdded(const lethe::log::Entry& entry);

private:
    explicit Logger(QObject* parent = nullptr);
    ~Logger() override;

    static constexpr int kMaxRingSize = 4000;
    static constexpr qint64 kMaxLogFileBytes = 10LL * 1024 * 1024;

    void rotateLogFileIfNeededLocked();

    mutable QMutex m_mutex;
    QVector<Entry> m_entries;
    QFile m_file;
    QString m_logFilePath;
    std::atomic<int> m_minLevel{static_cast<int>(Level::Debug)};
    quint64 m_nextSeq = 1;
};

inline void debug(const QString& component, const QString& message) {
    Logger::instance().write(Level::Debug, component, message);
}

inline void info(const QString& component, const QString& message) {
    Logger::instance().write(Level::Info, component, message);
}

inline void warning(const QString& component, const QString& message) {
    Logger::instance().write(Level::Warning, component, message);
}

inline void error(const QString& component, const QString& message) {
    Logger::instance().write(Level::Error, component, message);
}

} // namespace lethe::log

Q_DECLARE_METATYPE(lethe::log::Entry)
