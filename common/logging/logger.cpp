#include "common/logging/logger.h"

#include <QDir>
#include <QFileInfo>
#include <QMutexLocker>
#include <QRegularExpression>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace lethe::log {

using namespace Qt::StringLiterals;

namespace {

bool openLogFileSecure(QFile& file, const QString& path) {
    const QByteArray rawPath = QFile::encodeName(path);
    const int fd = ::open(rawPath.constData(), O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        return false;
    }
    (void)::fchmod(fd, 0600);
    if (!file.open(fd, QIODevice::WriteOnly | QIODevice::Append | QIODevice::Unbuffered, QFileDevice::AutoCloseHandle)) {
        ::close(fd);
        return false;
    }
    return true;
}

} // namespace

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
    m_logFilePath = path;
    if (path.isEmpty()) {
        return;
    }
    QFileInfo info(path);
    QDir().mkpath(info.absolutePath());
    (void)openLogFileSecure(m_file, path);
    rotateLogFileIfNeededLocked();
}

void Logger::rotateLogFileIfNeededLocked() {
    if (!m_file.isOpen() || m_logFilePath.isEmpty()) {
        return;
    }
    if (m_file.size() < kMaxLogFileBytes) {
        return;
    }
    m_file.close();
    const QString rotated = m_logFilePath + u".1"_s;
    QFile::remove(rotated);
    (void)QFile::rename(m_logFilePath, rotated);
    (void)openLogFileSecure(m_file, m_logFilePath);
}

void Logger::setMinimumLevel(Level level) {
    m_minLevel.store(static_cast<int>(level), std::memory_order_relaxed);
}

Level Logger::minimumLevel() const {
    return static_cast<Level>(m_minLevel.load(std::memory_order_relaxed));
}

void Logger::write(Level level, const QString& component, const QString& message) {
    if (static_cast<int>(level) < m_minLevel.load(std::memory_order_relaxed)) {
        return;
    }

    Entry entry;
    entry.timestampMs = QDateTime::currentMSecsSinceEpoch();
    entry.level = level;
    entry.component = component;
    entry.message = redactSecrets(message);

    {
        QMutexLocker locker(&m_mutex);
        if (static_cast<int>(level) < m_minLevel.load(std::memory_order_relaxed)) {
            return;
        }
        entry.seq = m_nextSeq++;
        if (m_entries.size() >= kMaxRingSize) {
            m_entries.remove(0, kMaxRingSize / 4);
        }
        m_entries.append(entry);

        if (m_file.isOpen()) {
            rotateLogFileIfNeededLocked();
            if (m_file.isOpen()) {
                const auto ts = QDateTime::fromMSecsSinceEpoch(entry.timestampMs).toString(Qt::ISODateWithMs);
                const QByteArray line = (ts + u" ["_s + levelToString(entry.level) + u"] ["_s
                                         + entry.component + u"] "_s + entry.message + u'\n')
                                            .toUtf8();
                (void)m_file.write(line);
            }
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
