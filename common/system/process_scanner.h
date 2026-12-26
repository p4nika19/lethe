#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>

namespace lethe::sys {

struct ActiveProcessGroup {
    QString displayName;
    QString executablePath;
    QString cgroupPath;
    int processCount = 1;
    qint64 samplePid = 0;
};

QList<ActiveProcessGroup> scanActiveProcesses(bool currentUserOnly = true);
QSet<QString> canonicalizeExecutableTargets(const QStringList& executablePaths);
QList<qint64> findPidsByExecutablePaths(
    const QStringList& executablePaths,
    bool includeDescendants = true,
    std::optional<uint32_t> requiredUid = std::nullopt,
    bool rejectSystemSlice = false);
QList<qint64> findPidsByCanonicalTargets(
    const QSet<QString>& canonicalTargets,
    bool includeDescendants = true,
    std::optional<uint32_t> requiredUid = std::nullopt,
    bool rejectSystemSlice = false);
QString readProcessCgroupV2Path(qint64 pid);
qint64 readProcessParentPid(qint64 pid);
QString normalizeExecutablePath(const QString& rawPath);

} // namespace lethe::sys
