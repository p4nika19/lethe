#include "common/logging/logger.h"

#include <QDir>
#include <QFileInfo>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QTextStream>

namespace lethe::log {

using namespace Qt::StringLiterals;

QString levelToString(Level level) {
    switch (level) {
    case Level::Debug:
        return u"DEBUG"_s;
    case Level::Info:
        return u"INFO"_s;
    case Level::Warning:
        return u"WARN"_s;
    case Level::Error:
        return u"ERROR"_s;
    }
    return u"INFO"_s;
}

QString redactSecrets(const QString& input) {
    static const QRegularExpression vpnUriRe(uR"(vpn://[A-Za-z0-9_\-=+/]+)"_s);
    static const QRegularExpression keyFieldRe(
        uR"(((?:PrivateKey|PresharedKey|PreSharedKey|HeaderProtectionKey|private_key|preshared_key|header_protection_key|client_priv_key|psk_key|password)\s*[=:]\s*\"?)([^\s\"',}\]]+))"_s,
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression b64KeyRe(uR"((?<![A-Za-z0-9+/=])[A-Za-z0-9+/]{43}=(?![A-Za-z0-9+/=]))"_s);
    static const QRegularExpression hexKeyRe(uR"((?<![0-9a-fA-F])[0-9a-fA-F]{64}(?![0-9a-fA-F]))"_s);

    QString out = input;
    out.replace(vpnUriRe, u"vpn://[REDACTED]"_s);
    out.replace(keyFieldRe, u"\\1[REDACTED]"_s);
    out.replace(b64KeyRe, u"[REDACTED_KEY]"_s);
    out.replace(hexKeyRe, u"[REDACTED_HEX]"_s);
    return out;
}

Logger& Logger::instance() {
    static Logger inst;
    return inst;
}

Logger::Logger(QObject* parent) : QObject(parent) {
    qRegisterMetaType<lethe::log::Entry>("lethe::log::Entry");
    m_entries.reserve(kMaxRingSize);
}

Logger::~Logger() {
    if (m_file.isOpen()) {
        m_file.flush();
        m_file.close();
    }
}

void Logger::setLogFilePath(const QString& path) {
    QMutexLocker locker(&m_mutex);
    if (m_file.isOpen()) {
        m_file.close();
    }
    if (path.isEmpty()) {
        return;
    }
    QFileInfo info(path);
    QDir().mkpath(info.absolutePath());
    m_file.setFileName(path);
    (void)m_file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
}

void Logger::setMinimumLevel(Level level) {
    QMutexLocker locker(&m_mutex);
    m_minLevel = level;
}

Level Logger::minimumLevel() const {
    QMutexLocker locker(&m_mutex);
    return m_minLevel;
}

void Logger::write(Level level, const QString& component, const QString& message) {
    Entry entry;
    entry.timestampMs = QDateTime::currentMSecsSinceEpoch();
    entry.level = level;
    entry.component = component;
    entry.message = redactSecrets(message);

    {
        QMutexLocker locker(&m_mutex);
        if (static_cast<int>(level) < static_cast<int>(m_minLevel)) {
            return;
        }
        if (m_entries.size() >= kMaxRingSize) {
            m_entries.remove(0, kMaxRingSize / 4);
        }
        m_entries.append(entry);

        if (m_file.isOpen()) {
            const auto ts = QDateTime::fromMSecsSinceEpoch(entry.timestampMs).toString(Qt::ISODateWithMs);
            QTextStream stream(&m_file);
            stream << ts << u" ["_s << levelToString(entry.level) << u"] ["_s << entry.component << u"] "_s
                   << entry.message << u'\n';
            stream.flush();
        }
    }

    emit entryAdded(entry);
}

QVector<Entry> Logger::recentEntries() const {
    QMutexLocker locker(&m_mutex);
    return m_entries;
}

QString Logger::exportFormatted() const {
    QMutexLocker locker(&m_mutex);
    QString out;
    out.reserve(m_entries.size() * 96);
    for (const auto& entry : m_entries) {
        const auto ts = QDateTime::fromMSecsSinceEpoch(entry.timestampMs).toString(Qt::ISODateWithMs);
        out += ts + u" ["_s + levelToString(entry.level) + u"] ["_s + entry.component + u"] "_s + entry.message
            + u'\n';
    }
    return out;
}

void Logger::clear() {
    QMutexLocker locker(&m_mutex);
    m_entries.clear();
}

} // namespace lethe::log
