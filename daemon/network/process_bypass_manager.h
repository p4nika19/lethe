#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <cstdint>
#include <expected>
#include <optional>

namespace lethe::daemon {

class ProcessBypassManager final : public QObject {
    Q_OBJECT

public:
    static constexpr const char* kCgroupName = "lethe_split";
    static constexpr const char* kCgroupDir = "/sys/fs/cgroup/lethe_split";

    explicit ProcessBypassManager(QObject* parent = nullptr);
    ~ProcessBypassManager() override;

    static bool isCgroupV2Available();
    static void recoverStaleCgroup();

    std::expected<void, QString> start(
        const QStringList& targetExecutables,
        std::optional<uint32_t> ownerUid = std::nullopt);
    void stop();

    bool isActive() const { return m_active; }

private slots:
    void scanAndAssign();

private:
    bool ensureCgroupExists() const;
    static bool writePidToCgroup(qint64 pid, const QString& cgroupProcsPath);
    static bool restorePidToOriginalCgroup(qint64 pid, const QString& originalRelCgroup);
    static QSet<qint64> readCurrentCgroupPids();

    QStringList m_targetExecutables;
    QSet<QString> m_canonicalTargets;
    std::optional<uint32_t> m_ownerUid;
    // Maps moved PID -> its original relative cgroup v2 path (without leading '/')
    QHash<qint64, QString> m_originalCgroups;
    QTimer m_timer;
    bool m_active = false;
};

} // namespace lethe::daemon
