#include "daemon/network/process_bypass_manager.h"

#include "common/logging/logger.h"
#include "common/system/process_scanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <sys/stat.h>
#include <unistd.h>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

namespace {

qint64 readParentPid(qint64 pid) {
    QFile f(u"/proc/%1/stat"_s.arg(pid));
    if (!f.open(QIODevice::ReadOnly)) {
        return 0;
    }
    const QByteArray data = f.readAll();
    const qsizetype rparen = data.lastIndexOf(')');
    if (rparen < 0 || rparen + 2 >= data.size()) {
        return 0;
    }
    const QList<QByteArray> fields = data.mid(rparen + 2).split(' ');
    if (fields.size() < 2) {
        return 0;
    }
    bool ok = false;
    const qint64 ppid = fields[1].toLongLong(&ok);
    return ok ? ppid : 0;
}

QString findUserSliceFallbackProcs(qint64 pid) {
    struct stat st {};
    const QByteArray procPath = u"/proc/%1"_s.arg(pid).toUtf8();
    if (::stat(procPath.constData(), &st) != 0) {
        return {};
    }
    const QString userDirPath = u"/sys/fs/cgroup/user.slice/user-%1.slice"_s.arg(st.st_uid);
    QDir userDir(userDirPath);
    if (!userDir.exists()) {
        return {};
    }
    // Prefer an existing session-*.scope leaf cgroup (never system.slice/lethed.service!)
    const QStringList scopes = userDir.entryList({u"session-*.scope"_s}, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& scope : scopes) {
        const QString procs = userDir.filePath(scope + u"/cgroup.procs"_s);
        if (QFileInfo::exists(procs)) {
            return procs;
        }
    }
    const QString userProcs = userDir.filePath(u"cgroup.procs"_s);
    if (QFileInfo::exists(userProcs)) {
        return userProcs;
    }
    return {};
}

} // namespace

ProcessBypassManager::ProcessBypassManager(QObject* parent) : QObject(parent) {
    connect(&m_timer, &QTimer::timeout, this, &ProcessBypassManager::scanAndAssign);
}

ProcessBypassManager::~ProcessBypassManager() {
    stop();
}

bool ProcessBypassManager::isCgroupV2Available() {
    return QFileInfo::exists(u"/sys/fs/cgroup/cgroup.controllers"_s);
}

bool ProcessBypassManager::ensureCgroupExists() const {
    const QString dirPath = QString::fromLatin1(kCgroupDir);
    if (QDir(dirPath).exists()) {
        return true;
    }
    return QDir().mkpath(dirPath);
}

bool ProcessBypassManager::writePidToCgroup(qint64 pid, const QString& cgroupProcsPath) const {
    QFile f(cgroupProcsPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Unbuffered)) {
        return false;
    }
    const QByteArray data = QByteArray::number(pid) + "\n";
    return f.write(data) == data.size();
}

void ProcessBypassManager::restorePidToOriginalCgroup(qint64 pid, const QString& originalRelCgroup) const {
    if (!QFileInfo::exists(u"/proc/%1"_s.arg(pid))) {
        return;
    }

    // Protect against PID reuse: only migrate if the PID is actually still inside our cgroup
    const QString curCg = sys::readProcessCgroupV2Path(pid);
    if (curCg != QString::fromLatin1(kCgroupName) && curCg != u"lethe_bypass"_s) {
        return;
    }

    QStringList candidates;
    if (!originalRelCgroup.isEmpty()
        && originalRelCgroup != QString::fromLatin1(kCgroupName)
        && originalRelCgroup != u"lethe_bypass"_s
        && !originalRelCgroup.contains(u"lethed.service"_s)) {
        candidates.append(u"/sys/fs/cgroup/"_s + originalRelCgroup + u"/cgroup.procs"_s);
    }

    // Fall back to user's own session scope or init.scope (NEVER system.slice/lethed.service!)
    const QString userFallback = findUserSliceFallbackProcs(pid);
    if (!userFallback.isEmpty()) {
        candidates.append(userFallback);
    }
    candidates.append(u"/sys/fs/cgroup/init.scope/cgroup.procs"_s);
    candidates.append(u"/sys/fs/cgroup/cgroup.procs"_s);

    for (const QString& procsPath : candidates) {
        if (QFileInfo::exists(procsPath) && writePidToCgroup(pid, procsPath)) {
            return;
        }
    }
}

std::expected<void, QString> ProcessBypassManager::start(const QStringList& targetExecutables) {
    m_targetExecutables = targetExecutables;
    if (m_targetExecutables.isEmpty()) {
        stop();
        return {};
    }

    if (!isCgroupV2Available()) {
        return std::unexpected(u"Unified cgroup v2 (/sys/fs/cgroup/cgroup.controllers) is not available"_s);
    }

    if (!ensureCgroupExists()) {
        return std::unexpected(u"Failed to create cgroup v2 directory %1 (requires root)"_s
                                   .arg(QString::fromLatin1(kCgroupDir)));
    }

    m_active = true;
    scanAndAssign();
    m_timer.start(1000);
    log::info(u"SplitApp"_s, u"Watching %1 split-tunnel application(s) via cgroup v2 '%2'"_s
                                 .arg(m_targetExecutables.size())
                                 .arg(QString::fromLatin1(kCgroupName)));
    return {};
}

void ProcessBypassManager::updateExecutables(const QStringList& targetExecutables) {
    m_targetExecutables = targetExecutables;
    if (m_targetExecutables.isEmpty()) {
        stop();
        return;
    }
    if (!m_active) {
        (void)start(targetExecutables);
        return;
    }
    scanAndAssign();
}

void ProcessBypassManager::stop() {
    m_timer.stop();
    if (!m_active) {
        return;
    }

    // Restore every tracked PID to its original systemd cgroup
    for (auto it = m_originalCgroups.cbegin(); it != m_originalCgroups.cend(); ++it) {
        restorePidToOriginalCgroup(it.key(), it.value());
    }
    m_originalCgroups.clear();

    // Evacuate any remaining child PIDs forked inside our cgroup (retry up to 3 passes against fork races)
    const QString procsFile = QString::fromLatin1(kCgroupDir) + u"/cgroup.procs"_s;
    for (int pass = 0; pass < 3; ++pass) {
        QFile remaining(procsFile);
        if (!remaining.open(QIODevice::ReadOnly)) {
            break;
        }
        const QList<QByteArray> lines = remaining.readAll().split('\n');
        remaining.close();
        int moved = 0;
        for (const QByteArray& line : lines) {
            bool ok = false;
            const qint64 pid = line.trimmed().toLongLong(&ok);
            if (ok && pid > 1) {
                restorePidToOriginalCgroup(pid, {});
                ++moved;
            }
        }
        if (moved == 0) {
            break;
        }
    }

    (void)QDir().rmdir(QString::fromLatin1(kCgroupDir));
    (void)QDir().rmdir(u"/sys/fs/cgroup/lethe_bypass"_s);
    m_active = false;
}

void ProcessBypassManager::scanAndAssign() {
    if (!m_active || m_targetExecutables.isEmpty()) {
        return;
    }

    const QString procsFile = QString::fromLatin1(kCgroupDir) + u"/cgroup.procs"_s;
    const QString selfName = QString::fromLatin1(kCgroupName);
    const QList<qint64> matchedList = sys::findPidsByExecutablePaths(m_targetExecutables, true);
    const QSet<qint64> matchedSet(matchedList.cbegin(), matchedList.cend());

    // 1. Move any previously assigned PIDs that are no longer in the target list back to their original cgroup
    int restoredCount = 0;
    for (auto it = m_originalCgroups.begin(); it != m_originalCgroups.end();) {
        const qint64 pid = it.key();
        if (!QFileInfo::exists(u"/proc/%1"_s.arg(pid))) {
            it = m_originalCgroups.erase(it);
            continue;
        }
        if (!matchedSet.contains(pid)) {
            restorePidToOriginalCgroup(pid, it.value());
            it = m_originalCgroups.erase(it);
            ++restoredCount;
        } else {
            ++it;
        }
    }

    // 2. Assign newly matched PIDs (and record original cgroup only after successful move)
    int newlyMoved = 0;
    for (const qint64 pid : matchedList) {
        const QString currentCg = sys::readProcessCgroupV2Path(pid);
        if (currentCg == selfName) {
            if (!m_originalCgroups.contains(pid)) {
                // Inherit original cgroup from parent PID if spawned inside lethe_split
                const qint64 ppid = readParentPid(pid);
                const QString inherited = m_originalCgroups.value(ppid);
                m_originalCgroups.insert(pid, inherited);
            }
            continue;
        }
        if (writePidToCgroup(pid, procsFile)) {
            if (!m_originalCgroups.contains(pid)) {
                m_originalCgroups.insert(pid, currentCg);
            }
            ++newlyMoved;
        }
    }

    if (newlyMoved > 0 || restoredCount > 0) {
        log::info(u"SplitApp"_s, u"cgroup v2 '%1': +%2 assigned, -%3 restored (%4 active PIDs)"_s
                                     .arg(selfName)
                                     .arg(newlyMoved)
                                     .arg(restoredCount)
                                     .arg(m_originalCgroups.size()));
    }
}

} // namespace lethe::daemon
