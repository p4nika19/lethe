#include "daemon/network/process_bypass_manager.h"

#include "common/logging/logger.h"
#include "common/system/process_scanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>

#include <sys/stat.h>
#include <unistd.h>

namespace lethe::daemon {

using namespace Qt::StringLiterals;

namespace {

QStringList findUserSliceFallbackProcs(qint64 pid) {
    QStringList out;
    struct stat st {};
    const QByteArray procPath = u"/proc/%1"_s.arg(pid).toUtf8();
    if (::stat(procPath.constData(), &st) != 0) {
        return out;
    }
    const QString userDirPath = u"/sys/fs/cgroup/user.slice/user-%1.slice"_s.arg(st.st_uid);
    QDir userDir(userDirPath);
    if (!userDir.exists()) {
        return out;
    }

    // 1. Prefer an existing leaf scope inside user@<uid>.service/app.slice (avoids EBUSY on parent slice)
    const QString appSlicePath = userDir.filePath(u"user@%1.service/app.slice"_s.arg(st.st_uid));
    QDir appSliceDir(appSlicePath);
    if (appSliceDir.exists()) {
        const QStringList appLeaves = appSliceDir.entryList(
            {u"*.scope"_s, u"*.service"_s}, QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& leaf : appLeaves) {
            const QString procs = appSliceDir.filePath(leaf + u"/cgroup.procs"_s);
            if (QFileInfo::exists(procs)) {
                out.append(procs);
                break;
            }
        }
    }

    // 2. Existing session-*.scope leaf cgroup (never system.slice/lethed.service!)
    const QStringList scopes = userDir.entryList({u"session-*.scope"_s}, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& scope : scopes) {
        const QString procs = userDir.filePath(scope + u"/cgroup.procs"_s);
        if (QFileInfo::exists(procs)) {
            out.append(procs);
        }
    }

    // 3. Direct user-<uid>.slice/cgroup.procs if no subtree_control conflict
    const QString userProcs = userDir.filePath(u"cgroup.procs"_s);
    if (QFileInfo::exists(userProcs)) {
        out.append(userProcs);
    }
    return out;
}

void evacuateCgroupDir(const QString& dirPath, bool (*restoreFn)(qint64, const QString&)) {
    const QString procsFile = dirPath + u"/cgroup.procs"_s;
    if (!QFileInfo::exists(procsFile)) {
        return;
    }
    for (int pass = 0; pass < 4; ++pass) {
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
            if (ok && pid > 1 && restoreFn(pid, {})) {
                ++moved;
            }
        }
        if (moved == 0) {
            break;
        }
        QThread::msleep(10);
    }
    if (!QDir().rmdir(dirPath) && QDir(dirPath).exists()) {
        log::warning(u"SplitApp"_s, u"Could not remove cgroup directory %1 (may still have exiting tasks)"_s.arg(dirPath));
    }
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

void ProcessBypassManager::recoverStaleCgroup() {
    if (!isCgroupV2Available()) {
        return;
    }
    const QString curDir = QString::fromLatin1(kCgroupDir);
    if (QDir(curDir).exists()) {
        log::info(u"SplitApp"_s, u"Crash recovery: evacuating stale cgroup %1"_s.arg(curDir));
        evacuateCgroupDir(curDir, &ProcessBypassManager::restorePidToOriginalCgroup);
    }
    const QString legacyDir = u"/sys/fs/cgroup/lethe_bypass"_s;
    if (QDir(legacyDir).exists()) {
        evacuateCgroupDir(legacyDir, &ProcessBypassManager::restorePidToOriginalCgroup);
    }
}

bool ProcessBypassManager::ensureCgroupExists() const {
    const QString dirPath = QString::fromLatin1(kCgroupDir);
    if (QDir(dirPath).exists()) {
        return true;
    }
    return QDir().mkpath(dirPath);
}

bool ProcessBypassManager::writePidToCgroup(qint64 pid, const QString& cgroupProcsPath) {
    QFile f(cgroupProcsPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Unbuffered)) {
        return false;
    }
    const QByteArray data = QByteArray::number(pid) + "\n";
    return f.write(data) == data.size();
}

QSet<qint64> ProcessBypassManager::readCurrentCgroupPids() {
    QSet<qint64> pids;
    QFile f(QString::fromLatin1(kCgroupDir) + u"/cgroup.procs"_s);
    if (!f.open(QIODevice::ReadOnly)) {
        return pids;
    }
    const QByteArray data = f.readAll();
    qsizetype pos = 0;
    while (pos < data.size()) {
        qsizetype nl = data.indexOf('\n', pos);
        if (nl < 0) {
            nl = data.size();
        }
        bool ok = false;
        const qint64 pid = QByteArrayView(data).sliced(pos, nl - pos).trimmed().toLongLong(&ok);
        pos = nl + 1;
        if (ok && pid > 1) {
            pids.insert(pid);
        }
    }
    return pids;
}

bool ProcessBypassManager::restorePidToOriginalCgroup(qint64 pid, const QString& originalRelCgroup) {
    if (!QFileInfo::exists(u"/proc/%1"_s.arg(pid))) {
        return false;
    }

    // Protect against PID reuse: only migrate if the PID is actually still inside our cgroup
    const QString curCg = sys::readProcessCgroupV2Path(pid);
    if (curCg != QString::fromLatin1(kCgroupName) && curCg != u"lethe_bypass"_s) {
        return false;
    }

    QStringList candidates;
    if (!originalRelCgroup.isEmpty()
        && originalRelCgroup != QString::fromLatin1(kCgroupName)
        && originalRelCgroup != u"lethe_bypass"_s
        && !originalRelCgroup.contains(u"lethed.service"_s)) {
        candidates.append(u"/sys/fs/cgroup/"_s + originalRelCgroup + u"/cgroup.procs"_s);
    }

    candidates.append(findUserSliceFallbackProcs(pid));
    candidates.append(u"/sys/fs/cgroup/init.scope/cgroup.procs"_s);
    candidates.append(u"/sys/fs/cgroup/cgroup.procs"_s);

    for (const QString& procsPath : candidates) {
        if (QFileInfo::exists(procsPath) && writePidToCgroup(pid, procsPath)) {
            return true;
        }
    }
    return false;
}

std::expected<void, QString> ProcessBypassManager::start(
    const QStringList& targetExecutables,
    std::optional<uint32_t> ownerUid) {
    m_targetExecutables = targetExecutables;
    m_canonicalTargets = sys::canonicalizeExecutableTargets(targetExecutables);
    // Reject migrating root or system service UIDs (< 1000); scope strictly to requesting desktop user
    if (ownerUid.has_value() && *ownerUid >= 1000U) {
        m_ownerUid = ownerUid;
    } else if (!ownerUid.has_value()) {
        m_ownerUid.reset();
    } else {
        m_ownerUid.reset();
    }

    if (m_canonicalTargets.isEmpty()) {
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

void ProcessBypassManager::stop() {
    m_timer.stop();
    if (!m_active) {
        return;
    }

    for (auto it = m_originalCgroups.cbegin(); it != m_originalCgroups.cend(); ++it) {
        (void)restorePidToOriginalCgroup(it.key(), it.value());
    }
    m_originalCgroups.clear();

    evacuateCgroupDir(QString::fromLatin1(kCgroupDir), &ProcessBypassManager::restorePidToOriginalCgroup);
    if (QDir(u"/sys/fs/cgroup/lethe_bypass"_s).exists()) {
        evacuateCgroupDir(u"/sys/fs/cgroup/lethe_bypass"_s, &ProcessBypassManager::restorePidToOriginalCgroup);
    }

    m_canonicalTargets.clear();
    m_ownerUid.reset();
    m_active = false;
}

void ProcessBypassManager::scanAndAssign() {
    if (!m_active || m_canonicalTargets.isEmpty()) {
        return;
    }

    const QString procsFile = QString::fromLatin1(kCgroupDir) + u"/cgroup.procs"_s;
    const QString selfName = QString::fromLatin1(kCgroupName);

    // Scope strictly to requesting user UID (when known) and ALWAYS reject root/system.slice!
    const QList<qint64> matchedList = sys::findPidsByCanonicalTargets(
        m_canonicalTargets, true, m_ownerUid, true);
    const QSet<qint64> matchedSet(matchedList.cbegin(), matchedList.cend());

    // Single read of cgroup.procs avoids per-PID /proc/<pid>/cgroup opens AND catches orphaned children
    const QSet<qint64> currentInCgroup = readCurrentCgroupPids();

    int restoredCount = 0;
    for (auto it = m_originalCgroups.begin(); it != m_originalCgroups.end();) {
        const qint64 pid = it.key();
        if (!currentInCgroup.contains(pid)) {
            it = m_originalCgroups.erase(it);
            continue;
        }
        if (!matchedSet.contains(pid)) {
            (void)restorePidToOriginalCgroup(pid, it.value());
            it = m_originalCgroups.erase(it);
            ++restoredCount;
        } else {
            ++it;
        }
    }

    // Also evacuate any untracked/reparented PIDs sitting in lethe_split that no longer match
    for (const qint64 pid : currentInCgroup) {
        if (!matchedSet.contains(pid) && !m_originalCgroups.contains(pid)) {
            if (restorePidToOriginalCgroup(pid, {})) {
                ++restoredCount;
            }
        }
    }

    int newlyMoved = 0;
    for (const qint64 pid : matchedList) {
        if (currentInCgroup.contains(pid)) {
            if (!m_originalCgroups.contains(pid)) {
                const qint64 ppid = sys::readProcessParentPid(pid);
                const QString inherited = m_originalCgroups.value(ppid);
                m_originalCgroups.insert(pid, inherited);
            }
            continue;
        }
        const QString originalCg = sys::readProcessCgroupV2Path(pid);
        if (writePidToCgroup(pid, procsFile)) {
            if (!m_originalCgroups.contains(pid)) {
                m_originalCgroups.insert(pid, originalCg);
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
