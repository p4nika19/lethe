#include "common/system/process_scanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>

namespace lethe::sys {

using namespace Qt::StringLiterals;

namespace {

QString readProcExe(const QString& pidStr) {
    const QByteArray linkPath = (u"/proc/"_s + pidStr + u"/exe"_s).toUtf8();
    std::array<char, 4096> buf{};
    const ssize_t n = ::readlink(linkPath.constData(), buf.data(), buf.size() - 1);
    if (n <= 0) {
        return {};
    }
    buf[static_cast<size_t>(n)] = '\0';
    return normalizeExecutablePath(QString::fromUtf8(buf.data(), static_cast<qsizetype>(n)));
}

QString readProcComm(const QString& pidStr) {
    QFile f(u"/proc/"_s + pidStr + u"/comm"_s);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(f.readAll()).trimmed();
}

QString readProcCgroupV2(const QString& pidStr) {
    QFile f(u"/proc/"_s + pidStr + u"/cgroup"_s);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QList<QByteArray> lines = f.readAll().split('\n');
    for (const QByteArray& line : lines) {
        if (line.startsWith("0::")) {
            QString path = QString::fromUtf8(line.mid(3)).trimmed();
            if (path.startsWith(u'/')) {
                path.remove(0, 1);
            }
            return path;
        }
    }
    return {};
}

qint64 readProcPpid(const QString& pidStr) {
    QFile f(u"/proc/"_s + pidStr + u"/stat"_s);
    if (!f.open(QIODevice::ReadOnly)) {
        return 0;
    }
    const QByteArray data = f.readAll();
    const qsizetype rparen = data.lastIndexOf(')');
    if (rparen < 0 || rparen + 2 >= data.size()) {
        return 0;
    }
    // After ") ": state ppid pgrp ...
    const QList<QByteArray> fields = data.mid(rparen + 2).split(' ');
    if (fields.size() < 2) {
        return 0;
    }
    bool ok = false;
    const qint64 ppid = fields[1].toLongLong(&ok);
    return ok ? ppid : 0;
}

bool isSelfOrVpnBinary(const QString& exePath) {
    const QString base = QFileInfo(exePath).fileName().toLower();
    return base == u"lethe"_s || base == u"lethed"_s || base == u"lethe-ctl"_s
        || base == u"amneziawg-go"_s;
}

} // namespace

QString normalizeExecutablePath(const QString& rawPath) {
    QString p = rawPath.trimmed();
    static const QString deletedSuffix = u" (deleted)"_s;
    if (p.endsWith(deletedSuffix)) {
        p.chop(deletedSuffix.size());
    }
    return p;
}

QList<ActiveProcessGroup> scanActiveProcesses(bool currentUserOnly) {
    const uid_t myUid = ::getuid();
    QDir procDir(u"/proc"_s);
    const QStringList entries = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

    QHash<QString, ActiveProcessGroup> grouped;
    for (const QString& entry : entries) {
        bool ok = false;
        const qint64 pid = entry.toLongLong(&ok);
        if (!ok || pid <= 0) {
            continue;
        }

        if (currentUserOnly) {
            struct stat st {};
            const QByteArray p = (u"/proc/"_s + entry).toUtf8();
            if (::stat(p.constData(), &st) != 0 || st.st_uid != myUid) {
                continue;
            }
        }

        const QString exe = readProcExe(entry);
        if (exe.isEmpty() || !exe.startsWith(u'/') || isSelfOrVpnBinary(exe)) {
            continue;
        }

        auto it = grouped.find(exe);
        if (it != grouped.end()) {
            it->processCount += 1;
            continue;
        }

        ActiveProcessGroup group;
        group.executablePath = exe;
        group.samplePid = pid;
        group.processCount = 1;
        group.cgroupPath = readProcCgroupV2(entry);
        const QString comm = readProcComm(entry);
        const QString base = QFileInfo(exe).fileName();
        group.displayName = base.isEmpty() ? comm : base;
        grouped.insert(exe, group);
    }

    QList<ActiveProcessGroup> out = grouped.values();
    std::sort(out.begin(), out.end(), [](const ActiveProcessGroup& a, const ActiveProcessGroup& b) {
        // Put user/desktop apps (/usr/bin, /usr/lib, /opt, /app, ~/.local) ahead of system daemons
        auto rank = [](const QString& p) {
            if (p.contains(u"firefox"_s) || p.contains(u"chrom"_s) || p.contains(u"brave"_s)
                || p.contains(u"vivaldi"_s) || p.contains(u"opera"_s) || p.contains(u"zen"_s)
                || p.contains(u"telegram"_s) || p.contains(u"discord"_s) || p.contains(u"steam"_s)
                || p.contains(u"qbittorrent"_s)) {
                return 0;
            }
            if (p.startsWith(u"/opt/"_s) || p.startsWith(u"/home/"_s) || p.startsWith(u"/usr/local/"_s)) {
                return 1;
            }
            if (p.startsWith(u"/usr/bin/"_s)) {
                return 2;
            }
            return 3;
        };
        const int ra = rank(a.executablePath.toLower());
        const int rb = rank(b.executablePath.toLower());
        if (ra != rb) {
            return ra < rb;
        }
        return a.displayName.compare(b.displayName, Qt::CaseInsensitive) < 0;
    });

    return out;
}

QString readProcessCgroupV2Path(qint64 pid) {
    if (pid <= 0) {
        return {};
    }
    return readProcCgroupV2(QString::number(pid));
}

QList<qint64> findPidsByExecutablePaths(const QStringList& executablePaths, bool includeDescendants) {
    QSet<QString> targets;
    for (const QString& raw : executablePaths) {
        const QString norm = normalizeExecutablePath(raw);
        if (!norm.isEmpty()) {
            targets.insert(norm);
            const QString canon = QFileInfo(norm).canonicalFilePath();
            if (!canon.isEmpty()) {
                targets.insert(canon);
            }
        }
    }
    if (targets.isEmpty()) {
        return {};
    }

    QList<qint64> matchedSeeds;
    QHash<qint64, QString> exeByPid;
    QStringList numericEntries;

    QDir procDir(u"/proc"_s);
    const QStringList entries = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    numericEntries.reserve(entries.size());
    for (const QString& entry : entries) {
        bool ok = false;
        const qint64 pid = entry.toLongLong(&ok);
        if (!ok || pid <= 1) {
            continue;
        }
        numericEntries.append(entry);
        const QString exe = readProcExe(entry);
        if (!exe.isEmpty()) {
            exeByPid.insert(pid, exe);
            if (!isSelfOrVpnBinary(exe) && targets.contains(exe)) {
                matchedSeeds.append(pid);
            }
        }
    }

    if (!includeDescendants || matchedSeeds.isEmpty()) {
        return matchedSeeds;
    }

    QHash<qint64, QList<qint64>> childrenByParent;
    for (const QString& entry : numericEntries) {
        const qint64 pid = entry.toLongLong();
        const qint64 ppid = readProcPpid(entry);
        if (ppid > 1) {
            childrenByParent[ppid].append(pid);
        }
    }

    QSet<qint64> visited;
    QList<qint64> queue = matchedSeeds;
    for (const qint64 p : matchedSeeds) {
        visited.insert(p);
    }

    for (qsizetype i = 0; i < queue.size(); ++i) {
        const qint64 curr = queue[i];
        const auto kids = childrenByParent.value(curr);
        for (const qint64 child : kids) {
            if (visited.contains(child)) {
                continue;
            }
            const QString childExe = exeByPid.value(child);
            if (!childExe.isEmpty() && isSelfOrVpnBinary(childExe)) {
                continue;
            }
            visited.insert(child);
            queue.append(child);
        }
    }

    return queue;
}

} // namespace lethe::sys
