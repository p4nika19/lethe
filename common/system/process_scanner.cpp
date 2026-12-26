#include "common/system/process_scanner.h"

#include <QFileInfo>
#include <QHash>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>

namespace lethe::sys {

using namespace Qt::StringLiterals;

namespace {

bool parsePositivePid(const char* name, qint64& outPid) {
    if (!name || *name < '1' || *name > '9') {
        return false;
    }
    const char* end = name;
    while (*end >= '0' && *end <= '9') {
        ++end;
    }
    if (*end != '\0') {
        return false;
    }
    qint64 val = 0;
    const auto [ptr, ec] = std::from_chars(name, end, val);
    if (ec != std::errc{} || ptr != end || val <= 0) {
        return false;
    }
    outPid = val;
    return true;
}

QString readProcExeAt(int procDirFd, const char* pidName) {
    std::array<char, 64> rel{};
    const int rlen = std::snprintf(rel.data(), rel.size(), "%s/exe", pidName);
    if (rlen <= 0 || rlen >= static_cast<int>(rel.size())) {
        return {};
    }
    std::array<char, 4096> buf{};
    const ssize_t n = ::readlinkat(procDirFd, rel.data(), buf.data(), buf.size() - 1);
    if (n <= 0) {
        return {};
    }
    buf[static_cast<size_t>(n)] = '\0';
    return normalizeExecutablePath(QString::fromUtf8(buf.data(), static_cast<qsizetype>(n)));
}

QString readProcFileSmallAt(int procDirFd, const char* pidName, const char* leaf) {
    std::array<char, 64> rel{};
    const int rlen = std::snprintf(rel.data(), rel.size(), "%s/%s", pidName, leaf);
    if (rlen <= 0 || rlen >= static_cast<int>(rel.size())) {
        return {};
    }
    const int fd = ::openat(procDirFd, rel.data(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return {};
    }
    std::array<char, 4096> buf{};
    const ssize_t n = ::read(fd, buf.data(), buf.size() - 1);
    ::close(fd);
    if (n <= 0) {
        return {};
    }
    return QString::fromUtf8(buf.data(), static_cast<qsizetype>(n));
}

QString parseCgroupV2FromText(const QString& text) {
    qsizetype pos = 0;
    while (pos < text.size()) {
        qsizetype nl = text.indexOf(u'\n', pos);
        if (nl < 0) {
            nl = text.size();
        }
        const QStringView line = QStringView(text).sliced(pos, nl - pos);
        pos = nl + 1;
        if (line.startsWith(u"0::"_s)) {
            QString path = line.sliced(3).trimmed().toString();
            if (path.startsWith(u'/')) {
                path.remove(0, 1);
            }
            return path;
        }
    }
    return {};
}

QString readProcCgroupV2At(int procDirFd, const char* pidName) {
    const QString content = readProcFileSmallAt(procDirFd, pidName, "cgroup");
    return content.isEmpty() ? QString{} : parseCgroupV2FromText(content);
}

qint64 readProcPpidAt(int procDirFd, const char* pidName) {
    std::array<char, 64> rel{};
    const int rlen = std::snprintf(rel.data(), rel.size(), "%s/stat", pidName);
    if (rlen <= 0 || rlen >= static_cast<int>(rel.size())) {
        return 0;
    }
    const int fd = ::openat(procDirFd, rel.data(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return 0;
    }
    std::array<char, 1024> buf{};
    const ssize_t n = ::read(fd, buf.data(), buf.size() - 1);
    ::close(fd);
    if (n <= 0) {
        return 0;
    }
    buf[static_cast<size_t>(n)] = '\0';

    const char* rparen = std::strrchr(buf.data(), ')');
    if (!rparen || rparen[1] != ' ' || rparen[2] == '\0') {
        return 0;
    }
    // After ") ": <state> <ppid> ...
    const char* p = rparen + 2;
    while (*p != '\0' && *p != ' ') {
        ++p;
    }
    while (*p == ' ') {
        ++p;
    }
    const char* start = p;
    while (*p >= '0' && *p <= '9') {
        ++p;
    }
    qint64 ppid = 0;
    const auto [ptr, ec] = std::from_chars(start, p, ppid);
    return (ec == std::errc{} && ptr == p && ppid > 0) ? ppid : 0;
}

bool isSelfOrVpnBinary(const QString& exePath) {
    const QString base = QFileInfo(exePath).fileName().toLower();
    return base == u"lethe"_s || base == u"lethed"_s || base == u"lethe-ctl"_s
        || base == u"amneziawg-go"_s;
}

bool isRejectedCgroup(const QString& cgPath) {
    return cgPath.isEmpty() || cgPath == u"init.scope"_s || cgPath.startsWith(u"system.slice"_s);
}

struct ScannedPidMeta {
    qint64 pid = 0;
    std::array<char, 24> name{};
    uint32_t uid = 0;
};

} // namespace

QString normalizeExecutablePath(const QString& rawPath) {
    QString p = rawPath.trimmed();
    static const QString deletedSuffix = u" (deleted)"_s;
    if (p.endsWith(deletedSuffix)) {
        p.chop(deletedSuffix.size());
    }
    return p;
}

QSet<QString> canonicalizeExecutableTargets(const QStringList& executablePaths) {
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
    return targets;
}

QList<ActiveProcessGroup> scanActiveProcesses(bool currentUserOnly) {
    const uid_t myUid = ::getuid();
    DIR* dir = ::opendir("/proc");
    if (!dir) {
        return {};
    }
    const int procFd = ::dirfd(dir);
    if (procFd < 0) {
        ::closedir(dir);
        return {};
    }

    QHash<QString, ActiveProcessGroup> grouped;
    while (const struct dirent* ent = ::readdir(dir)) {
        qint64 pid = 0;
        if (!parsePositivePid(ent->d_name, pid)) {
            continue;
        }

        if (currentUserOnly) {
            struct stat st {};
            if (::fstatat(procFd, ent->d_name, &st, 0) != 0 || st.st_uid != myUid) {
                continue;
            }
        }

        const QString exe = readProcExeAt(procFd, ent->d_name);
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
        group.cgroupPath = readProcCgroupV2At(procFd, ent->d_name);
        const QString comm = readProcFileSmallAt(procFd, ent->d_name, "comm").trimmed();
        const QString base = QFileInfo(exe).fileName();
        group.displayName = base.isEmpty() ? comm : base;
        grouped.insert(exe, group);
    }

    ::closedir(dir);

    QList<ActiveProcessGroup> out = grouped.values();
    std::sort(out.begin(), out.end(), [](const ActiveProcessGroup& a, const ActiveProcessGroup& b) {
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
    const int procFd = ::open("/proc", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (procFd < 0) {
        return {};
    }
    std::array<char, 24> pidStr{};
    std::snprintf(pidStr.data(), pidStr.size(), "%lld", static_cast<long long>(pid));
    const QString cg = readProcCgroupV2At(procFd, pidStr.data());
    ::close(procFd);
    return cg;
}

qint64 readProcessParentPid(qint64 pid) {
    if (pid <= 1) {
        return 0;
    }
    const int procFd = ::open("/proc", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (procFd < 0) {
        return 0;
    }
    std::array<char, 24> pidStr{};
    std::snprintf(pidStr.data(), pidStr.size(), "%lld", static_cast<long long>(pid));
    const qint64 ppid = readProcPpidAt(procFd, pidStr.data());
    ::close(procFd);
    return ppid;
}

QList<qint64> findPidsByCanonicalTargets(
    const QSet<QString>& targets,
    bool includeDescendants,
    std::optional<uint32_t> requiredUid,
    bool rejectSystemSlice) {
    if (targets.isEmpty()) {
        return {};
    }

    DIR* dir = ::opendir("/proc");
    if (!dir) {
        return {};
    }
    const int procFd = ::dirfd(dir);
    if (procFd < 0) {
        ::closedir(dir);
        return {};
    }

    QList<qint64> matchedSeeds;
    QList<ScannedPidMeta> candidateMetas;
    candidateMetas.reserve(256);

    while (const struct dirent* ent = ::readdir(dir)) {
        qint64 pid = 0;
        if (!parsePositivePid(ent->d_name, pid) || pid <= 1) {
            continue;
        }

        struct stat st {};
        if (::fstatat(procFd, ent->d_name, &st, 0) != 0) {
            continue;
        }
        if (requiredUid.has_value() && st.st_uid != *requiredUid) {
            continue;
        }
        if (rejectSystemSlice && st.st_uid == 0) {
            continue;
        }

        if (includeDescendants) {
            ScannedPidMeta meta;
            meta.pid = pid;
            meta.uid = st.st_uid;
            std::strncpy(meta.name.data(), ent->d_name, meta.name.size() - 1);
            candidateMetas.append(meta);
        }

        const QString exe = readProcExeAt(procFd, ent->d_name);
        if (!exe.isEmpty() && !isSelfOrVpnBinary(exe) && targets.contains(exe)) {
            if (rejectSystemSlice) {
                const QString cg = readProcCgroupV2At(procFd, ent->d_name);
                if (isRejectedCgroup(cg)) {
                    continue;
                }
            }
            matchedSeeds.append(pid);
        }
    }

    if (!includeDescendants || matchedSeeds.isEmpty()) {
        ::closedir(dir);
        return matchedSeeds;
    }

    // Only read /proc/<pid>/stat for processes already matching the UID scope (and only when seeds exist!)
    QHash<qint64, QList<qint64>> childrenByParent;
    QHash<qint64, const ScannedPidMeta*> metaByPid;
    metaByPid.reserve(candidateMetas.size());
    for (const auto& meta : candidateMetas) {
        metaByPid.insert(meta.pid, &meta);
        const qint64 ppid = readProcPpidAt(procFd, meta.name.data());
        if (ppid > 1) {
            childrenByParent[ppid].append(meta.pid);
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
            const auto* childMeta = metaByPid.value(child, nullptr);
            if (!childMeta) {
                continue;
            }
            const QString childExe = readProcExeAt(procFd, childMeta->name.data());
            if (!childExe.isEmpty() && isSelfOrVpnBinary(childExe)) {
                continue;
            }
            if (rejectSystemSlice) {
                const QString cg = readProcCgroupV2At(procFd, childMeta->name.data());
                if (isRejectedCgroup(cg)) {
                    continue;
                }
            }
            visited.insert(child);
            queue.append(child);
        }
    }

    ::closedir(dir);
    return queue;
}

QList<qint64> findPidsByExecutablePaths(
    const QStringList& executablePaths,
    bool includeDescendants,
    std::optional<uint32_t> requiredUid,
    bool rejectSystemSlice) {
    return findPidsByCanonicalTargets(
        canonicalizeExecutableTargets(executablePaths), includeDescendants, requiredUid, rejectSystemSlice);
}

} // namespace lethe::sys
