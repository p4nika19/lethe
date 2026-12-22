#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <expected>

namespace lethe::daemon {

class ProcessBypassManager final : public QObject {
    Q_OBJECT

public:
    static constexpr const char* kCgroupName = "lethe_split";
    static constexpr const char* kCgroupDir = "/sys/fs/cgroup/lethe_split";

    explicit ProcessBypassManager(QObject* parent = nullptr);
    ~ProcessBypassManager() override;

    static bool isCgroupV2Available();

    std::expected<void, QString> start(const QStringList& targetExecutables);
    void updateExecutables(const QStringList& targetExecutables);
    void stop();

    bool isActive() const { return m_active; }
    int matchedPidCount() const { return static_cast<int>(m_originalCgroups.size()); }

private slots:
    void scanAndAssign();

private:
    bool ensureCgroupExists() const;
    bool writePidToCgroup(qint64 pid, const QString& cgroupProcsPath) const;
    void restorePidToOriginalCgroup(qint64 pid, const QString& originalRelCgroup) const;

    QStringList m_targetExecutables;
    // Maps moved PID -> its original relative cgroup v2 path (without leading '/')
    QHash<qint64, QString> m_originalCgroups;
    QTimer m_timer;
    bool m_active = false;
};

} // namespace lethe::daemon
