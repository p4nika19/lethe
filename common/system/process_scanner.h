#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace lethe::sys {

struct ActiveProcessGroup {
    QString displayName;
    QString executablePath;
    QString cgroupPath;
    int processCount = 1;
    qint64 samplePid = 0;
};

QList<ActiveProcessGroup> scanActiveProcesses(bool currentUserOnly = true);
QList<qint64> findPidsByExecutablePaths(const QStringList& executablePaths, bool includeDescendants = true);
QString readProcessCgroupV2Path(qint64 pid);
QString normalizeExecutablePath(const QString& rawPath);

} // namespace lethe::sys
