#include "client/ui/controllers/app_controller.h"

#include "client/core/import_export/config_importer.h"
#include "client/core/import_export/qr_codec.h"
#include "common/crypto/keys.h"
#include "common/ipc/ipc_protocol.h"
#include "common/logging/logger.h"
#include "common/network/cidr.h"
#include "common/protocol/awg_presets.h"
#include "common/protocol/vpn_uri.h"
#include "common/system/process_scanner.h"
#include "daemon/network/firewall_manager.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QLocale>
#include <QMimeData>
#include <QPointer>
#include <QProcess>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent>

#include <algorithm>
#include <unistd.h>

namespace lethe {
namespace ui {

using namespace Qt::StringLiterals;

namespace {

[[maybe_unused]] constexpr const char* kTranslatedCatalogStrings[] = {
    QT_TRANSLATE_NOOP("Presets", "AWG 3.1 Balanced Stealth"),
    QT_TRANSLATE_NOOP("Presets", "Header protection key, randomized ranges, trailers, and adaptive padding for modern DPI."),
    QT_TRANSLATE_NOOP("Presets", "AWG 2.0 Range Headers"),
    QT_TRANSLATE_NOOP("Presets", "S1–S4 packet framing plus randomized H1–H4 magic header intervals without v3.1 timers."),
    QT_TRANSLATE_NOOP("Presets", "AWG 1.5 QUIC / DNS Disguise"),
    QT_TRANSLATE_NOOP("Presets", "CPS I1/I2 signature pre-handshake packets mimicking QUIC initial and DNS traffic."),
    QT_TRANSLATE_NOOP("Presets", "Aggressive DPI Resistance"),
    QT_TRANSLATE_NOOP("Presets", "Higher junk burst, larger init/response padding, CPS disguise, and v3.1 header protection."),
    QT_TRANSLATE_NOOP("Presets", "Low-Overhead Interactive"),
    QT_TRANSLATE_NOOP("Presets", "Minimal per-packet transport overhead (S4=0) with clean handshake obfuscation for gaming/VoIP."),
    QT_TRANSLATE_NOOP("Presets", "Vanilla WireGuard"),
    QT_TRANSLATE_NOOP("Presets", "Clears all AmneziaWG obfuscation extensions for standard WireGuard interoperability."),
    QT_TRANSLATE_NOOP("Doctor", "Daemon Privileges"),
    QT_TRANSLATE_NOOP("Doctor", "Running with CAP_NET_ADMIN / root"),
    QT_TRANSLATE_NOOP("Doctor", "Running unprivileged (simulation mode supported; use systemd lethed for real tunnels)"),
    QT_TRANSLATE_NOOP("Doctor", "amneziawg-go Binary"),
    QT_TRANSLATE_NOOP("Doctor", "Not found in PATH — install amneziawg-go to establish live tunnels"),
    QT_TRANSLATE_NOOP("Doctor", "Kernel amneziawg Module"),
    QT_TRANSLATE_NOOP("Doctor", "Loaded in /proc/modules"),
    QT_TRANSLATE_NOOP("Doctor", "Not loaded (userspace amneziawg-go will be used)"),
    QT_TRANSLATE_NOOP("Doctor", "TUN Device (/dev/net/tun)"),
    QT_TRANSLATE_NOOP("Doctor", "Available"),
    QT_TRANSLATE_NOOP("Doctor", "Missing /dev/net/tun"),
    QT_TRANSLATE_NOOP("Doctor", "systemd-resolved D-Bus"),
    QT_TRANSLATE_NOOP("Doctor", "org.freedesktop.resolve1 reachable"),
    QT_TRANSLATE_NOOP("Doctor", "Not active on system D-Bus"),
    QT_TRANSLATE_NOOP("Doctor", "nftables Kill Switch"),
    QT_TRANSLATE_NOOP("Doctor", "nft binary available (atomic inet lethe_guard table)"),
    QT_TRANSLATE_NOOP("Doctor", "nft binary missing"),
    QT_TRANSLATE_NOOP("Doctor", "Daemon IPC"),
    QT_TRANSLATE_NOOP("Doctor", "lethed daemon not reachable"),
};

std::optional<uint32_t> optUintFromMap(
    const QVariantMap& m,
    const QString& key,
    const QString& fieldLabel,
    QStringList* parseErrors) {
    const QString s = m.value(key).toString().trimmed();
    if (s.isEmpty()) {
        return std::nullopt;
    }
    bool ok = false;
    const qulonglong v = s.toULongLong(&ok);
    if (!ok || v > 0xFFFFFFFFULL) {
        if (parseErrors) {
            parseErrors->append(u"%1: invalid unsigned integer '%2'"_s.arg(fieldLabel, s));
        }
        return std::nullopt;
    }
    return static_cast<uint32_t>(v);
}

QStringList splitListField(const QString& raw) {
    QStringList out;
    for (const QString& part : raw.split(u',')) {
        const QString t = part.trimmed();
        if (!t.isEmpty()) {
            out.append(t);
        }
    }
    return out;
}

bool isValidDomainName(const QString& domain) {
    if (domain.isEmpty() || domain.size() > 253 || !domain.contains(u'.')) {
        return false;
    }
    static const QRegularExpression re(
        uR"(^(?=.{1,253}$)(?:[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?\.)+[A-Za-z]{2,63}$)"_s);
    return re.match(domain).hasMatch();
}

QVariantList buildActiveProcessesVariant(
    const QList<sys::ActiveProcessGroup>& groups,
    const QStringList& excludedApps) {
    QVariantList list;
    list.reserve(groups.size());
    for (const auto& g : groups) {
        list.append(QVariantMap{
            {u"name"_s, g.displayName},
            {u"path"_s, g.executablePath},
            {u"cgroup"_s, g.cgroupPath},
            {u"count"_s, g.processCount},
            {u"pid"_s, g.samplePid},
            {u"excluded"_s, excludedApps.contains(g.executablePath)},
        });
    }
    return list;
}

} // namespace

AppController::AppController(QObject* parent) : QObject(parent) {
    m_settings = core::AppSettings::load();

    m_connectionManager = std::make_unique<core::ConnectionManager>(
        &m_daemonClient, &m_profileManager, &m_settings, this);
    m_diagnosticsManager = std::make_unique<core::DiagnosticsManager>(
        &m_daemonClient, &m_profileManager, this);

    m_profileModel = std::make_unique<ProfileListModel>(&m_profileManager, this);
    m_allProfilesModel = std::make_unique<ProfileListModel>(&m_profileManager, this);
    m_allProfilesModel->setFilteringEnabled(false);
    m_logModel = std::make_unique<LogListModel>(this);

    m_toastTimer.setSingleShot(true);
    connect(&m_toastTimer, &QTimer::timeout, this, [this] {
        m_toastMessage.clear();
        emit toastChanged();
    });

    m_clipboardClearTimer.setSingleShot(true);
    connect(&m_clipboardClearTimer, &QTimer::timeout, this, [this] {
        if (m_lastSecretClipboardText.isEmpty()) {
            return;
        }
        if (QClipboard* cb = QGuiApplication::clipboard(); cb && cb->text() == m_lastSecretClipboardText) {
            cb->clear();
        }
        crypto::secureWipe(m_lastSecretClipboardText);
    });

    // Fallback uptime/handshake ticker (restarted on daemon telemetry so we only emit at 1 Hz, not 2 Hz)
    connect(&m_clockTimer, &QTimer::timeout, this, [this] {
        if (isConnected()) {
            emit telemetryChanged();
        }
    });
    m_clockTimer.start(1000);

    m_elevationPollTimer.setInterval(200);
    connect(&m_elevationPollTimer, &QTimer::timeout, this, [this] {
        ++m_elevationPollAttempts;
        m_switchingDaemonSocket = true;
        const bool switched = m_daemonClient.trySwitchSocket(ipc::systemDaemonSocketPath(), 150);
        m_switchingDaemonSocket = false;
        if (switched) {
            m_elevationPollTimer.stop();
            m_elevatingDaemon = false;
            m_daemonMode = DaemonMode::System;
            if (m_embeddedServer) {
                m_embeddedServer->stop();
                m_embeddedServer.reset();
                m_embeddedDaemon.reset();
            }
            const QString pending = m_pendingConnectProfileId;
            m_pendingConnectProfileId.clear();
            emit daemonStateChanged();
            refreshDaemonPrivileges(false);
            m_connectionManager->refreshStatus();
            runDoctor();
            showToast(tr("Privileged lethed service connected"));
            if (!pending.isEmpty()) {
                m_connectionManager->connectProfile(pending);
            }
            return;
        }
        if (m_elevationPollAttempts >= 150) { // 30s timeout
            m_elevationPollTimer.stop();
            m_elevatingDaemon = false;
            m_pendingConnectProfileId.clear();
            emit daemonStateChanged();
            showToast(tr("Timed out waiting for privileged lethed service"), true);
        }
    });

    m_daemonReconnectTimer.setSingleShot(true);
    connect(&m_daemonReconnectTimer, &QTimer::timeout, this, &AppController::attemptDaemonReconnect);

    connect(&m_profileManager, &core::ProfileManager::profilesChanged, this, [this] {
        const QString prevId = m_selectedProfileId;
        ensureSelectedProfileValid();
        if (m_selectedProfileId != prevId) {
            emit selectedProfileIdChanged();
            emit selectedProfileChanged();
        }
        emit selectedProfileMetaChanged();
        emit splitFirewallChanged();
    });
    connect(&m_profileManager, &core::ProfileManager::lockStateChanged, this, [this] {
        emit vaultStateChanged();
    });

    connect(&m_daemonClient, &core::DaemonClient::connectionChanged, this, [this](bool connected) {
        if (!connected && !m_switchingDaemonSocket) {
            m_daemonPrivileged = false;
            m_daemonMode = DaemonMode::Offline;
            if (!m_headless && !m_elevatingDaemon) {
                m_daemonReconnectAttempts = 0;
                m_daemonReconnectTimer.start(1200);
            }
        }
        emit daemonStateChanged();
    });

    connect(m_connectionManager.get(), &core::ConnectionManager::connectionStateChanged, this,
            [this](const ipc::TelemetrySnapshot& snap) {
                const QString activeId =
                    (snap.state == ipc::TunnelState::Disconnected) ? QString{} : snap.activeProfileId;
                m_profileModel->setActiveProfileId(activeId);
                m_allProfilesModel->setActiveProfileId(activeId);
                emit connectionStateChanged();
                emit telemetryChanged();
            });
    connect(m_connectionManager.get(), &core::ConnectionManager::telemetryChanged, this,
            [this](const ipc::TelemetrySnapshot&) {
                if (isConnected()) {
                    m_clockTimer.start(1000); // Synchronize fallback ticker so we emit once per second
                }
                emit telemetryChanged();
            });
    connect(m_connectionManager.get(), &core::ConnectionManager::trafficHistoryUpdated,
            this, &AppController::rebuildTrafficHistoryCache);
    connect(m_connectionManager.get(), &core::ConnectionManager::errorOccurred,
            this, [this](const QString& msg) { showToast(msg, true); });

    connect(m_diagnosticsManager.get(), &core::DiagnosticsManager::doctorReportReady,
            this, [this](const ipc::DoctorReport& report) {
                m_lastDoctorReport = report;
                rebuildDoctorChecks(report);
            });
    connect(m_diagnosticsManager.get(), &core::DiagnosticsManager::profilePingUpdated, this,
            [this](const QString& id, int) {
                if (id == m_selectedProfileId) {
                    emit selectedProfileMetaChanged();
                }
            });
    connect(m_diagnosticsManager.get(), &core::DiagnosticsManager::benchmarkProgress, this,
            [this](int completed, int total) {
                m_benchmarkCompleted = completed;
                m_benchmarkTotal = total;
                emit diagnosticsChanged();
            });
    connect(m_diagnosticsManager.get(), &core::DiagnosticsManager::benchmarkFinished, this,
            [this](int reachable, int total) {
                m_benchmarkRunning = false;
                const bool shouldSort = m_sortAfterBenchmark;
                m_sortAfterBenchmark = false;
                if (shouldSort) {
                    m_profileModel->sortByLatency();
                    m_allProfilesModel->sortByLatency();
                }
                emit diagnosticsChanged();
                showToast(tr("Ping complete: %1/%2 reachable").arg(reachable).arg(total));
            });
    connect(m_diagnosticsManager.get(), &core::DiagnosticsManager::networkProbeReady,
            this, [this](const core::NetworkProbeResult&) {
                emit diagnosticsChanged();
            });
    connect(m_diagnosticsManager.get(), &core::DiagnosticsManager::networkProbeFinished,
            this, [this](const core::NetworkProbeResult&) {
                m_probeRunning = false;
                emit diagnosticsChanged();
            });
}

AppController::~AppController() {
    m_elevationPollTimer.stop();
    m_daemonReconnectTimer.stop();
    m_toastTimer.stop();
    m_clockTimer.stop();
    m_clipboardClearTimer.stop();
    crypto::secureWipe(m_lastSecretClipboardText);

    // Close daemon IPC silently so no signals/callbacks fire on a destroying controller
    m_daemonClient.disconnect(this);
    m_daemonClient.closeSilently();
    detachPkexecProcess(false);

    if (m_translatorInstalled) {
        QCoreApplication::removeTranslator(&m_translator);
        m_translatorInstalled = false;
    }
    if (m_embeddedServer) {
        m_embeddedServer->stop();
    }
}

void AppController::detachPkexecProcess(bool terminateFirst) {
    if (!m_pkexecProcess) {
        return;
    }
    if (m_pkexecProcess->state() != QProcess::NotRunning) {
        QProcess* raw = m_pkexecProcess.release();
        raw->disconnect(this);
        raw->setParent(nullptr);
        // Clean up heap allocation automatically once pkexec finishes (eliminates leak)
        QObject::connect(raw, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                         raw, &QObject::deleteLater);
        if (terminateFirst) {
            raw->terminate();
        }
    } else {
        m_pkexecProcess.reset();
    }
}

QString AppController::fileUrlToLocalPath(const QUrl& url) {
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}

void AppController::saveSettingsAndWarn() {
    if (!m_settings.save()) {
        const QString msg = tr("Failed to save settings");
        log::warning(u"Settings"_s, msg);
        showToast(msg, true);
    }
}

void AppController::commitSplitTunnelChange() {
    saveSettingsAndWarn();
    m_connectionManager->syncSplitTunnel();
    emit splitFirewallChanged();
    emit settingsChanged();
}

void AppController::attachQmlEngine(QQmlEngine* engine) {
    m_qmlEngine = engine;
}

void AppController::applyLanguage(const QString& langCode) {
    const bool wantRu = (langCode == u"ru"_s)
        || (langCode == u"auto"_s && QLocale::system().language() == QLocale::Russian);

    if (m_translatorInstalled) {
        QCoreApplication::removeTranslator(&m_translator);
        m_translatorInstalled = false;
    }

    if (wantRu && m_translator.load(u":/i18n/lethe_ru.qm"_s)) {
        QCoreApplication::installTranslator(&m_translator);
        m_translatorInstalled = true;
    }

    rebuildDoctorChecks(m_lastDoctorReport);

    if (m_qmlEngine) {
        m_qmlEngine->retranslate();
    }

    emit languageChanged();
    emit daemonStateChanged();
    emit connectionStateChanged();
    emit telemetryChanged();
    emit trafficHistoryChanged();
    emit selectedProfileMetaChanged();
    emit diagnosticsChanged();
    emit settingsChanged();
}

void AppController::rebuildDoctorChecks(const ipc::DoctorReport& report) {
    QVariantList checks;
    checks.reserve(report.checks.size());
    for (const auto& c : report.checks) {
        QString severity = u"ok"_s;
        if (!c.ok) {
            const bool isHardBlocker = (c.name == u"TUN Device (/dev/net/tun)"_s
                                        || c.name == u"Daemon IPC"_s);
            severity = isHardBlocker ? u"err"_s : u"warn"_s;
        }
        checks.append(QVariantMap{
            {u"name"_s, QCoreApplication::translate("Doctor", c.name.toUtf8().constData())},
            {u"ok"_s, c.ok},
            {u"severity"_s, severity},
            {u"detail"_s, QCoreApplication::translate("Doctor", c.detail.toUtf8().constData())},
        });
    }
    m_doctorChecks = checks;
    emit diagnosticsChanged();
}

void AppController::rebuildTrafficHistoryCache() {
    const auto& hist = m_connectionManager->trafficHistory();
    m_cachedRxHistory.clear();
    m_cachedTxHistory.clear();
    m_cachedRxHistory.reserve(hist.size());
    m_cachedTxHistory.reserve(hist.size());
    double maxVal = 1024.0;
    for (const auto& s : hist) {
        m_cachedRxHistory.append(s.rxBytesPerSec);
        m_cachedTxHistory.append(s.txBytesPerSec);
        maxVal = std::max({maxVal, s.rxBytesPerSec, s.txBytesPerSec});
    }
    m_cachedMaxHistoryRate = maxVal * 1.15;
    emit trafficHistoryChanged();
}

int AppController::languageIndex() const {
    if (m_settings.language == u"ru"_s) return 1;
    if (m_settings.language == u"en"_s) return 2;
    return 0;
}

void AppController::setLanguage(const QString& lang) {
    const QString norm = (lang == u"ru"_s || lang == u"en"_s) ? lang : u"auto"_s;
    const bool wantRu = (norm == u"ru"_s)
        || (norm == u"auto"_s && QLocale::system().language() == QLocale::Russian);
    if (m_settings.language == norm && m_translatorInstalled == wantRu) {
        return;
    }
    m_settings.language = norm;
    saveSettingsAndWarn();
    applyLanguage(norm);
}

void AppController::setLanguageByIndex(int index) {
    if (index == 1) setLanguage(u"ru"_s);
    else if (index == 2) setLanguage(u"en"_s);
    else setLanguage(u"auto"_s);
}

QString AppController::daemonModeLabel() const {
    switch (m_daemonMode) {
    case DaemonMode::System:
        return tr("System Daemon");
    case DaemonMode::User:
        return tr("User Daemon");
    case DaemonMode::Embedded:
        return tr("Embedded Local");
    case DaemonMode::EmbeddedHeadless:
        return tr("Embedded (Headless)");
    case DaemonMode::Offline:
    default:
        return tr("Disconnected");
    }
}

void AppController::initialize(bool headless) {
    m_headless = headless;
    applyLanguage(m_settings.language);
    const QString logDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!logDir.isEmpty()) {
        log::Logger::instance().setLogFilePath(QDir(logDir).filePath(u"logs/lethe.log"_s));
    }

    if (auto res = m_profileManager.load(); !res) {
        log::warning(u"Vault"_s, res.error());
        if (m_profileManager.hasLoadError()) {
            showToast(res.error(), true);
        }
    }
    emit vaultStateChanged();

    if (!m_settings.lastProfileId.isEmpty() && m_profileManager.findPtrById(m_settings.lastProfileId)) {
        m_selectedProfileId = m_settings.lastProfileId;
    }
    ensureSelectedProfileValid();

    m_pendingAutoConnectOnLaunch = !headless && m_settings.connectOnLaunch
        && !m_selectedProfileId.isEmpty() && !vaultLocked();

    setupDaemonConnection(headless);
    runDoctor();
}

QString AppController::locateLethedBinary() {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).filePath(u"lethed"_s),
        u"/usr/local/bin/lethed"_s,
        u"/usr/bin/lethed"_s,
        u"/opt/lethe/bin/lethed"_s,
    };
    for (const QString& path : candidates) {
        const QFileInfo fi(path);
        if (fi.exists() && fi.isExecutable()) {
            return fi.absoluteFilePath();
        }
    }
    return QStandardPaths::findExecutable(u"lethed"_s);
}

void AppController::refreshDaemonPrivileges(bool connectAfterIfRequested) {
    if (!m_daemonClient.isConnected()) {
        m_daemonPrivileged = false;
        emit daemonStateChanged();
        return;
    }
    QPointer<AppController> guard(this);
    m_daemonClient.sendCommandAsync(u"ping"_s, {}, [guard, connectAfterIfRequested](std::expected<QJsonObject, QString> reply) {
        if (!guard) {
            return;
        }
        if (reply) {
            guard->m_daemonPrivileged = reply->value(u"privileged"_s).toBool(false);
        } else {
            guard->m_daemonPrivileged = false;
        }
        emit guard->daemonStateChanged();

        // Arm Strict Kill Switch immediately on launch when privileged daemon is reachable
        if (guard->m_daemonPrivileged && guard->m_settings.killSwitch.enabled
            && guard->m_settings.killSwitch.strictMode) {
            guard->m_connectionManager->syncKillSwitch();
        }

        // Defer connectOnLaunch until after initial privilege probe so we never abort fresh connections or pop bogus pkexec
        if (connectAfterIfRequested && guard->m_pendingAutoConnectOnLaunch) {
            guard->m_pendingAutoConnectOnLaunch = false;
            if (!guard->m_selectedProfileId.isEmpty() && !guard->vaultLocked()
                && !guard->m_connectionManager->isConnectedOrBusy()) {
                guard->connectSelected();
            }
        }
    });
}

void AppController::setupDaemonConnection(bool headless) {
    if (!headless) {
        if (m_daemonClient.connectToSocket(ipc::systemDaemonSocketPath(), 300)) {
            m_daemonMode = DaemonMode::System;
            refreshDaemonPrivileges(true);
            m_connectionManager->refreshStatus();
            emit daemonStateChanged();
            return;
        }
        if (m_daemonClient.connectToSocket(ipc::userDaemonSocketPath(), 300)) {
            m_daemonMode = DaemonMode::User;
            refreshDaemonPrivileges(true);
            m_connectionManager->refreshStatus();
            emit daemonStateChanged();
            return;
        }
    }

    // Launch embedded local TunnelDaemon over user runtime dir socket (never world-writable /tmp when XDG_RUNTIME_DIR exists)
    m_embeddedDaemon = std::make_unique<daemon::TunnelDaemon>(this);
    m_embeddedServer = std::make_unique<daemon::DaemonIpcServer>(m_embeddedDaemon.get(), this);

    QString sockBaseDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (sockBaseDir.isEmpty()) {
        sockBaseDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    }
    const QString embeddedSock = QDir(sockBaseDir).filePath(
        u"lethe-embedded-%1.sock"_s.arg(::getpid()));
    if (auto started = m_embeddedServer->start(embeddedSock)) {
        if (m_daemonClient.connectToSocket(embeddedSock, 1000)) {
            m_daemonMode = headless ? DaemonMode::EmbeddedHeadless : DaemonMode::Embedded;
            m_daemonPrivileged = (::geteuid() == 0);
            if (!m_daemonPrivileged && !m_settings.simulationMode) {
                log::info(u"Core"_s,
                          u"External lethed service not detected; will request root elevation via pkexec on connect"_s);
            }
            if (m_pendingAutoConnectOnLaunch) {
                m_pendingAutoConnectOnLaunch = false;
                connectSelected();
            }
        }
    } else {
        m_daemonMode = DaemonMode::Offline;
        m_daemonPrivileged = false;
        log::warning(u"IPC"_s, started.error());
    }
    emit daemonStateChanged();
}

void AppController::attemptDaemonReconnect() {
    if (m_daemonClient.isConnected() || m_elevatingDaemon) {
        return;
    }
    ++m_daemonReconnectAttempts;
    if (m_daemonClient.connectToSocket(ipc::systemDaemonSocketPath(), 250)) {
        m_daemonMode = DaemonMode::System;
        m_daemonReconnectAttempts = 0;
        refreshDaemonPrivileges(false);
        m_connectionManager->refreshStatus();
        runDoctor();
        emit daemonStateChanged();
        return;
    }
    if (m_daemonClient.connectToSocket(ipc::userDaemonSocketPath(), 250)) {
        m_daemonMode = DaemonMode::User;
        m_daemonReconnectAttempts = 0;
        refreshDaemonPrivileges(false);
        m_connectionManager->refreshStatus();
        emit daemonStateChanged();
        return;
    }
    if (m_daemonReconnectAttempts <= 6) {
        const int delayMs = std::min(10000, 1500 * m_daemonReconnectAttempts);
        m_daemonReconnectTimer.start(delayMs);
    } else if (!m_embeddedServer) {
        setupDaemonConnection(m_headless);
    }
}

void AppController::startPrivilegedDaemon(const QString& connectProfileIdAfter) {
    // Non-destructively probe system daemon socket (keeps embedded daemon alive if unavailable!)
    m_switchingDaemonSocket = true;
    const bool switched = m_daemonClient.trySwitchSocket(ipc::systemDaemonSocketPath(), 250);
    m_switchingDaemonSocket = false;
    if (switched) {
        m_daemonMode = DaemonMode::System;
        if (m_embeddedServer) {
            m_embeddedServer->stop();
            m_embeddedServer.reset();
            m_embeddedDaemon.reset();
        }
        emit daemonStateChanged();
        refreshDaemonPrivileges(false);
        m_connectionManager->refreshStatus();
        runDoctor();
        if (!connectProfileIdAfter.isEmpty()) {
            m_connectionManager->connectProfile(connectProfileIdAfter);
        }
        return;
    }

    if (m_elevatingDaemon) {
        return;
    }

    const QString lethedPath = locateLethedBinary();
    if (lethedPath.isEmpty()) {
        showToast(tr("lethed binary not found next to lethe"), true);
        return;
    }
    const QString pkexec = QStandardPaths::findExecutable(u"pkexec"_s);
    if (pkexec.isEmpty()) {
        showToast(tr("pkexec not found — start 'sudo lethed' manually"), true);
        return;
    }

    m_elevatingDaemon = true;
    m_pendingConnectProfileId = connectProfileIdAfter;
    m_elevationPollAttempts = 0;
    emit daemonStateChanged();

    log::info(u"Core"_s, u"Requesting root elevation via pkexec for %1"_s.arg(lethedPath));
    showToast(tr("Authenticate via Polkit to start privileged lethed service"));

    detachPkexecProcess(true);
    m_pkexecProcess = std::make_unique<QProcess>(this);
    m_pkexecProcess->setProcessChannelMode(QProcess::MergedChannels);

    connect(m_pkexecProcess.get(), &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError err) {
                if (err != QProcess::FailedToStart || !m_elevatingDaemon) {
                    return;
                }
                m_elevationPollTimer.stop();
                m_elevatingDaemon = false;
                m_pendingConnectProfileId.clear();
                emit daemonStateChanged();
                showToast(tr("Failed to launch pkexec for lethed"), true);
            });

    connect(m_pkexecProcess.get(),
            qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this](int exitCode, QProcess::ExitStatus status) {
                const QString output = m_pkexecProcess
                    ? QString::fromUtf8(m_pkexecProcess->readAll()).trimmed()
                    : QString{};
                if (status != QProcess::NormalExit || exitCode != 0) {
                    if (!output.isEmpty()) {
                        log::warning(u"Core"_s, u"pkexec failed (%1): %2"_s.arg(exitCode).arg(output));
                    } else {
                        log::warning(u"Core"_s, u"pkexec exited with code %1"_s.arg(exitCode));
                    }
                    if (m_elevatingDaemon) {
                        m_elevationPollTimer.stop();
                        m_elevatingDaemon = false;
                        m_pendingConnectProfileId.clear();
                        emit daemonStateChanged();
                        showToast((exitCode == 126 || exitCode == 127)
                                      ? tr("Polkit authentication cancelled or denied")
                                      : tr("Failed to launch pkexec for lethed"),
                                  true);
                    }
                }
            });

    m_pkexecProcess->start(
        pkexec, {lethedPath, u"--socket"_s, ipc::systemDaemonSocketPath(), u"--daemonize"_s});
    m_elevationPollTimer.start();
}

void AppController::ensureSelectedProfileValid() {
    if (!m_selectedProfileId.isEmpty() && m_profileManager.findPtrById(m_selectedProfileId)) {
        m_profileModel->setSelectedProfileId(m_selectedProfileId);
        m_allProfilesModel->setSelectedProfileId(m_selectedProfileId);
        return;
    }
    if (!m_profileManager.profiles().isEmpty()) {
        m_selectedProfileId = m_profileManager.profiles().first().id;
    } else {
        m_selectedProfileId.clear();
    }
    m_profileModel->setSelectedProfileId(m_selectedProfileId);
    m_allProfilesModel->setSelectedProfileId(m_selectedProfileId);
}

QString AppController::appVersion() const {
    return QString::fromLatin1(LETHE_VERSION_STR);
}

QString AppController::uiFontFamily() const {
    const QString fam = QGuiApplication::font().family();
    return fam.isEmpty() ? u"sans-serif"_s : fam;
}

void AppController::setTheme(const QString& theme) {
    const QString norm = (theme == u"light"_s) ? u"light"_s : u"dark"_s;
    if (m_settings.theme == norm) {
        return;
    }
    m_settings.theme = norm;
    saveSettingsAndWarn();
    emit appearanceChanged();
    emit settingsChanged();
}

void AppController::toggleTheme() {
    setTheme(darkMode() ? u"light"_s : u"dark"_s);
}

void AppController::dismissToast() {
    m_toastTimer.stop();
    if (!m_toastMessage.isEmpty()) {
        m_toastMessage.clear();
        emit toastChanged();
    }
}

void AppController::selectProfile(const QString& id) {
    if (m_selectedProfileId == id) {
        return;
    }
    m_selectedProfileId = id;
    m_profileModel->setSelectedProfileId(id);
    m_allProfilesModel->setSelectedProfileId(id);
    m_settings.lastProfileId = id;
    saveSettingsAndWarn();
    emit selectedProfileIdChanged();
    emit selectedProfileMetaChanged();
    emit selectedProfileChanged();
    emit splitFirewallChanged();
}

QString AppController::obfSummaryForProfile(const core::TunnelProfile* p) const {
    if (!p) {
        return u"—"_s;
    }
    const auto& o = p->config.iface.obfuscation;
    if (!o.hasAnyAwgParams()) {
        return tr("Standard WireGuard (no obfuscation)");
    }
    QStringList parts;
    if (o.jc) parts.append(u"Jc=%1"_s.arg(*o.jc));
    if (o.s1 || o.s2) {
        parts.append(u"S=%1/%2/%3/%4"_s
                         .arg(o.s1.value_or(0))
                         .arg(o.s2.value_or(0))
                         .arg(o.s3.value_or(0))
                         .arg(o.s4.value_or(0)));
    }
    if (!o.headerProtectionKey.isEmpty()) parts.append(u"HPK"_s);
    if (!o.i1.isEmpty()) parts.append(u"CPS"_s);
    if (protocol::parseBoolFlag(o.randomTrailers)) parts.append(tr("Trailers"));
    return parts.join(u" · "_s);
}

QString AppController::selectedProfileName() const {
    if (const auto* p = m_profileManager.findPtrById(m_selectedProfileId)) {
        return p->config.name;
    }
    return tr("No tunnel selected");
}

QString AppController::selectedProfileEndpoint() const {
    if (const auto* p = m_profileManager.findPtrById(m_selectedProfileId)) {
        return p->config.peer.endpointString();
    }
    return u"—"_s;
}

QString AppController::selectedProfileVersion() const {
    if (const auto* p = m_profileManager.findPtrById(m_selectedProfileId)) {
        return protocol::versionToTag(p->config.detectVersion());
    }
    return u"—"_s;
}

QString AppController::selectedProfileIp() const {
    if (const auto* p = m_profileManager.findPtrById(m_selectedProfileId)) {
        return p->config.iface.addresses.value(0, u"—"_s);
    }
    return u"—"_s;
}

QString AppController::selectedProfileObfSummary() const {
    return obfSummaryForProfile(m_profileManager.findPtrById(m_selectedProfileId));
}

QString AppController::selectedProfileDns() const {
    if (const auto* p = m_profileManager.findPtrById(m_selectedProfileId)) {
        return p->config.iface.dnsServers.isEmpty() ? tr("System") : p->config.iface.dnsServers.join(u", "_s);
    }
    return u"—"_s;
}

int AppController::selectedProfileMtu() const {
    if (const auto* p = m_profileManager.findPtrById(m_selectedProfileId)) {
        return p->config.iface.mtu;
    }
    return 1376;
}

int AppController::selectedProfilePingMs() const {
    if (const auto* p = m_profileManager.findPtrById(m_selectedProfileId)) {
        return p->lastPingMs;
    }
    return core::kPingUnknown;
}

bool AppController::selectedProfileFavorite() const {
    if (const auto* p = m_profileManager.findPtrById(m_selectedProfileId)) {
        return p->favorite;
    }
    return false;
}

bool AppController::selectedProfileFailover() const {
    if (const auto* p = m_profileManager.findPtrById(m_selectedProfileId)) {
        return p->failoverMember;
    }
    return false;
}

int AppController::connectionState() const {
    return static_cast<int>(m_connectionManager->telemetry().state);
}

QString AppController::connectionStateText() const {
    switch (m_connectionManager->telemetry().state) {
    case ipc::TunnelState::Disconnected:
        return tr("Disconnected");
    case ipc::TunnelState::Connecting:
        return tr("Connecting");
    case ipc::TunnelState::Handshaking:
        return tr("Handshaking");
    case ipc::TunnelState::Connected:
        return tr("Connected");
    case ipc::TunnelState::Reconnecting:
        return tr("Reconnecting");
    case ipc::TunnelState::Disconnecting:
        return tr("Disconnecting");
    case ipc::TunnelState::Error:
        return tr("Error");
    }
    return tr("Disconnected");
}

bool AppController::isConnected() const {
    return m_connectionManager->telemetry().state == ipc::TunnelState::Connected;
}

bool AppController::isBusy() const {
    const auto st = m_connectionManager->telemetry().state;
    return st == ipc::TunnelState::Connecting || st == ipc::TunnelState::Handshaking
        || st == ipc::TunnelState::Reconnecting || st == ipc::TunnelState::Disconnecting;
}

QString AppController::activeProfileId() const {
    return m_connectionManager->telemetry().activeProfileId;
}

QString AppController::activeProfileName() const {
    return m_connectionManager->telemetry().activeProfileName;
}

QString AppController::activeProfileVersion() const {
    QString v = m_connectionManager->telemetry().protocolVersion;
    if (!v.isEmpty()) {
        return v;
    }
    if (const auto* p = m_profileManager.findPtrById(activeProfileId())) {
        return protocol::versionToTag(p->config.detectVersion());
    }
    return selectedProfileVersion();
}

QString AppController::activeProfileEndpoint() const {
    QString ep = m_connectionManager->telemetry().endpoint;
    if (!ep.isEmpty()) {
        return ep;
    }
    if (const auto* p = m_profileManager.findPtrById(activeProfileId())) {
        return p->config.peer.endpointString();
    }
    return selectedProfileEndpoint();
}

QString AppController::activeProfileIp() const {
    QString ip = m_connectionManager->telemetry().assignedIp;
    if (!ip.isEmpty()) {
        return ip;
    }
    if (const auto* p = m_profileManager.findPtrById(activeProfileId())) {
        return p->config.iface.addresses.value(0, u"—"_s);
    }
    return selectedProfileIp();
}

QString AppController::activeProfileDns() const {
    if (const auto* p = m_profileManager.findPtrById(activeProfileId())) {
        return p->config.iface.dnsServers.isEmpty() ? tr("System") : p->config.iface.dnsServers.join(u", "_s);
    }
    return selectedProfileDns();
}

QString AppController::activeProfileObfSummary() const {
    if (const auto* p = m_profileManager.findPtrById(activeProfileId())) {
        return obfSummaryForProfile(p);
    }
    return selectedProfileObfSummary();
}

int AppController::activeProfileMtu() const {
    if (const auto* p = m_profileManager.findPtrById(activeProfileId())) {
        return p->config.iface.mtu;
    }
    return selectedProfileMtu();
}

QString AppController::activeBackendName() const {
    QString b = m_connectionManager->telemetry().backendName;
    if (b.isEmpty() || b == u"idle"_s) {
        return tr("idle");
    }
    if (b == u"simulation"_s) {
        return tr("simulation");
    }
    return b;
}

QString AppController::activeInterfaceName() const {
    const QString n = m_connectionManager->telemetry().interfaceName;
    return n.isEmpty() ? m_settings.interfaceName : n;
}

QString AppController::formatRate(double bytesPerSec) const {
    if (bytesPerSec < 0.5) {
        return m_settings.useBitsPerSecond ? tr("0 bps") : tr("0 B/s");
    }
    if (m_settings.useBitsPerSecond) {
        const double bits = bytesPerSec * 8.0;
        if (bits >= 1e9) return tr("%1 Gbps").arg(bits / 1e9, 0, 'f', 2);
        if (bits >= 1e6) return tr("%1 Mbps").arg(bits / 1e6, 0, 'f', 2);
        if (bits >= 1e3) return tr("%1 Kbps").arg(bits / 1e3, 0, 'f', 1);
        return tr("%1 bps").arg(static_cast<qint64>(bits));
    }
    if (bytesPerSec >= 1024.0 * 1024.0 * 1024.0) return tr("%1 GiB/s").arg(bytesPerSec / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    if (bytesPerSec >= 1024.0 * 1024.0) return tr("%1 MiB/s").arg(bytesPerSec / (1024.0 * 1024.0), 0, 'f', 2);
    if (bytesPerSec >= 1024.0) return tr("%1 KiB/s").arg(bytesPerSec / 1024.0, 0, 'f', 1);
    return tr("%1 B/s").arg(static_cast<qint64>(bytesPerSec));
}

QString AppController::formatBytes(quint64 bytes) const {
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        return tr("%1 GiB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    }
    if (bytes >= 1024ULL * 1024ULL) {
        return tr("%1 MiB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 2);
    }
    if (bytes >= 1024ULL) {
        return tr("%1 KiB").arg(static_cast<double>(bytes) / 1024.0, 0, 'f', 1);
    }
    return tr("%1 B").arg(bytes);
}

QString AppController::rxRateText() const {
    return formatRate(m_connectionManager->telemetry().rxBytesPerSec);
}

QString AppController::txRateText() const {
    return formatRate(m_connectionManager->telemetry().txBytesPerSec);
}

QString AppController::rxTotalText() const {
    return formatBytes(m_connectionManager->telemetry().rxBytes);
}

QString AppController::txTotalText() const {
    return formatBytes(m_connectionManager->telemetry().txBytes);
}

QString AppController::peakRxText() const {
    return formatRate(m_connectionManager->peakRxBytesPerSec());
}

QString AppController::peakTxText() const {
    return formatRate(m_connectionManager->peakTxBytesPerSec());
}

QString AppController::uptimeText() const {
    const qint64 since = m_connectionManager->telemetry().connectedSinceMs;
    if (!isConnected() || since <= 0) {
        return u"00:00:00"_s;
    }
    const qint64 secs = std::max<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - since) / 1000LL);
    const qint64 h = secs / 3600;
    const qint64 m = (secs % 3600) / 60;
    const qint64 s = secs % 60;
    return u"%1:%2:%3"_s
        .arg(h, 2, 10, u'0')
        .arg(m, 2, 10, u'0')
        .arg(s, 2, 10, u'0');
}

QString AppController::handshakeAgeText() const {
    const qint64 hs = m_connectionManager->telemetry().lastHandshakeMs;
    if (hs <= 0) {
        return u"—"_s;
    }
    const qint64 age = std::max<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - hs) / 1000LL);
    if (age < 60) {
        return tr("%1s ago").arg(age);
    }
    return tr("%1m %2s ago").arg(age / 60).arg(age % 60);
}

bool AppController::killSwitchArmed() const {
    return m_connectionManager->telemetry().killSwitchArmed;
}

QString AppController::lastError() const {
    return m_connectionManager->telemetry().lastError;
}

QVariantList AppController::rxHistory() const {
    return m_cachedRxHistory;
}

QVariantList AppController::txHistory() const {
    return m_cachedTxHistory;
}

double AppController::maxHistoryRate() const {
    return m_cachedMaxHistoryRate;
}

QString AppController::maxHistoryRateText() const {
    return formatRate(m_cachedMaxHistoryRate);
}

QString AppController::publicIp() const {
    if (!m_diagnosticsManager->hasNetworkProbe()) {
        return u"—"_s;
    }
    const auto& res = m_diagnosticsManager->lastNetworkProbe();
    if (!res.publicIpv4.isEmpty()) {
        return res.publicIpv4;
    }
    return res.error.isEmpty() ? u"—"_s : tr("Unavailable");
}

QString AppController::dnsProbeText() const {
    if (!m_diagnosticsManager->hasNetworkProbe()) {
        return tr("Not tested");
    }
    const auto& res = m_diagnosticsManager->lastNetworkProbe();
    return res.dnsResolvedOk
        ? tr("Resolved in %1 ms").arg(res.dnsLatencyMs)
        : tr("DNS lookup pending/failed");
}

// Settings mutators
void AppController::setInterfaceName(const QString& v) {
    const QString cleaned = v.trimmed().left(15);
    if (!ipc::isValidTunnelInterfaceName(cleaned)) {
        showToast(tr("Invalid TUN interface name (use 1–15 letters, digits, '_' or '-')"), true);
        emit settingsChanged(); // Revert QML field back to valid stored value
        return;
    }
    if (cleaned == m_settings.interfaceName) {
        return;
    }
    m_settings.interfaceName = cleaned;
    saveSettingsAndWarn();
    emit splitFirewallChanged();
    emit settingsChanged();
}

void AppController::setSimulationMode(bool v) {
    if (m_settings.simulationMode == v) return;
    m_settings.simulationMode = v;
    saveSettingsAndWarn();
    emit settingsChanged();
}

void AppController::setUseBitsPerSecond(bool v) {
    if (m_settings.useBitsPerSecond == v) return;
    m_settings.useBitsPerSecond = v;
    saveSettingsAndWarn();
    emit appearanceChanged();
    emit settingsChanged();
    emit telemetryChanged();
    emit trafficHistoryChanged();
}

void AppController::setAutoReconnect(bool v) {
    if (m_settings.autoReconnect == v) return;
    m_settings.autoReconnect = v;
    saveSettingsAndWarn();
    emit settingsChanged();
}

void AppController::setFailoverEnabled(bool v) {
    if (m_settings.failoverEnabled == v) return;
    m_settings.failoverEnabled = v;
    saveSettingsAndWarn();
    emit settingsChanged();
}

void AppController::setHandshakeWatchdog(bool v) {
    if (m_settings.handshakeWatchdog == v) return;
    m_settings.handshakeWatchdog = v;
    saveSettingsAndWarn();
    emit settingsChanged();
}

void AppController::setHandshakeStaleSec(int v) {
    const int clamped = std::clamp(v, 60, 900);
    if (m_settings.handshakeStaleSec == clamped) return;
    m_settings.handshakeStaleSec = clamped;
    saveSettingsAndWarn();
    emit settingsChanged();
}

void AppController::setMinimizeToTray(bool v) {
    if (m_settings.minimizeToTray == v) return;
    m_settings.minimizeToTray = v;
    if (m_settings.launchAtLogin) {
        updateAutostartDesktopFile(true);
    }
    saveSettingsAndWarn();
    emit settingsChanged();
}

void AppController::setLaunchAtLogin(bool v) {
    if (m_settings.launchAtLogin == v) return;
    m_settings.launchAtLogin = v;
    updateAutostartDesktopFile(v);
    saveSettingsAndWarn();
    emit settingsChanged();
}

void AppController::setConnectOnLaunch(bool v) {
    if (m_settings.connectOnLaunch == v) return;
    m_settings.connectOnLaunch = v;
    saveSettingsAndWarn();
    emit settingsChanged();
}

void AppController::updateAutostartDesktopFile(bool enabled) {
    const QString autostartDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
        + u"/autostart"_s;
    const QString desktopPath = QDir(autostartDir).filePath(u"lethe.desktop"_s);
    if (!enabled) {
        if (QFile::exists(desktopPath) && !QFile::remove(desktopPath)) {
            showToast(tr("Failed to remove autostart entry"), true);
        }
        return;
    }
    QDir().mkpath(autostartDir);
    QSaveFile f(desktopPath);
    if (!f.open(QIODevice::WriteOnly)) {
        showToast(tr("Failed to write autostart entry"), true);
        return;
    }
    QString exePath = QCoreApplication::applicationFilePath();
    exePath.replace(u'\\', u"\\\\"_s);
    exePath.replace(u'"', u"\\\""_s);
    const QString execLine = m_settings.minimizeToTray
        ? u"\"%1\" --minimized"_s.arg(exePath)
        : u"\"%1\""_s.arg(exePath);
    const QString content =
        u"[Desktop Entry]\nType=Application\nName=Lethe\nComment=AmneziaWG VPN Client\nExec=%1\nX-GNOME-Autostart-enabled=true\n"_s
            .arg(execLine);
    f.write(content.toUtf8());
    if (!f.commit()) {
        showToast(tr("Failed to write autostart entry"), true);
    }
}

void AppController::setKillSwitchEnabled(bool v) {
    if (m_settings.killSwitch.enabled == v) return;
    m_settings.killSwitch.enabled = v;
    saveSettingsAndWarn();
    m_connectionManager->syncKillSwitch();
    emit splitFirewallChanged();
    emit settingsChanged();
}

void AppController::setKillSwitchStrict(bool v) {
    if (m_settings.killSwitch.strictMode == v) return;
    m_settings.killSwitch.strictMode = v;
    saveSettingsAndWarn();
    m_connectionManager->syncKillSwitch();
    emit splitFirewallChanged();
    emit settingsChanged();
}

void AppController::setKillSwitchAllowLan(bool v) {
    if (m_settings.killSwitch.allowLan == v) return;
    m_settings.killSwitch.allowLan = v;
    saveSettingsAndWarn();
    m_connectionManager->syncKillSwitch();
    emit splitFirewallChanged();
    emit settingsChanged();
}

void AppController::setKillSwitchBlockIpv6(bool v) {
    if (m_settings.killSwitch.blockIpv6Leaks == v) return;
    m_settings.killSwitch.blockIpv6Leaks = v;
    saveSettingsAndWarn();
    m_connectionManager->syncKillSwitch();
    emit splitFirewallChanged();
    emit settingsChanged();
}

void AppController::setKillSwitchBlockDns(bool v) {
    if (m_settings.killSwitch.blockDnsLeaks == v) return;
    m_settings.killSwitch.blockDnsLeaks = v;
    saveSettingsAndWarn();
    m_connectionManager->syncKillSwitch();
    emit splitFirewallChanged();
    emit settingsChanged();
}

void AppController::setTrayAvailable(bool available) {
    if (m_trayAvailable == available) {
        return;
    }
    m_trayAvailable = available;
    emit daemonStateChanged();
}

void AppController::setSplitMode(int mode) {
    const auto clamped = (mode >= 0 && mode <= 2) ? static_cast<ipc::SplitTunnelMode>(mode)
                                                  : ipc::SplitTunnelMode::AllTraffic;
    if (m_settings.splitTunnel.mode == clamped) return;
    m_settings.splitTunnel.mode = clamped;
    commitSplitTunnelChange();
}

void AppController::setSplitBypassLan(bool v) {
    if (m_settings.splitTunnel.bypassLan == v) return;
    m_settings.splitTunnel.bypassLan = v;
    commitSplitTunnelChange();
}

QVariantList AppController::obfuscationPresets() const {
    QVariantList out;
    for (const auto& p : protocol::builtinPresets()) {
        out.append(QVariantMap{
            {u"id"_s, p.id},
            {u"name"_s, QCoreApplication::translate("Presets", p.name.toUtf8().constData())},
            {u"summary"_s, QCoreApplication::translate("Presets", p.summary.toUtf8().constData())},
            {u"versionTag"_s, protocol::versionToTag(p.version)},
            {u"mtu"_s, p.recommendedMtu},
        });
    }
    return out;
}

void AppController::connectSelected() {
    if (m_selectedProfileId.isEmpty()) {
        showToast(tr("Import or create a tunnel profile first"), true);
        return;
    }
    if (!m_daemonClient.isConnected()) {
        attemptDaemonReconnect();
    }
    if (!m_settings.simulationMode && (!m_daemonClient.isConnected() || !m_daemonPrivileged)) {
        startPrivilegedDaemon(m_selectedProfileId);
        return;
    }
    m_connectionManager->connectProfile(m_selectedProfileId);
}

void AppController::connectProfile(const QString& id) {
    selectProfile(id);
    if (!m_daemonClient.isConnected()) {
        attemptDaemonReconnect();
    }
    if (!m_settings.simulationMode && (!m_daemonClient.isConnected() || !m_daemonPrivileged)) {
        startPrivilegedDaemon(id);
        return;
    }
    m_connectionManager->connectProfile(id);
}

void AppController::disconnectTunnel() {
    m_connectionManager->disconnectTunnel();
}

void AppController::toggleConnection() {
    if (m_connectionManager->telemetry().state == ipc::TunnelState::Disconnecting) {
        return;
    }
    if (m_connectionManager->isConnectedOrBusy()) {
        disconnectTunnel();
    } else {
        connectSelected();
    }
}

QVariantMap AppController::importFromText(const QString& rawText, const QString& group) {
    auto res = core::ConfigImporter::importFromText(rawText);
    if (!res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    const auto profile = m_profileManager.addProfile(res->config, group);
    if (!m_profileManager.lastSaveError().isEmpty()) {
        showToast(m_profileManager.lastSaveError(), true);
        return {{u"ok"_s, false}, {u"error"_s, m_profileManager.lastSaveError()}};
    }
    selectProfile(profile.id);
    showToast(tr("Imported '%1' (%2)").arg(profile.config.name, protocol::versionToTag(profile.config.detectVersion())));
    return {{u"ok"_s, true}, {u"id"_s, profile.id}, {u"name"_s, profile.config.name}};
}

QVariantMap AppController::importFromFileUrl(const QUrl& fileUrl, const QString& group) {
    const QString localPath = fileUrlToLocalPath(fileUrl);
    auto res = core::ConfigImporter::importFromFile(localPath);
    if (!res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    const auto profile = m_profileManager.addProfile(res->config, group);
    if (!m_profileManager.lastSaveError().isEmpty()) {
        showToast(m_profileManager.lastSaveError(), true);
        return {{u"ok"_s, false}, {u"error"_s, m_profileManager.lastSaveError()}};
    }
    selectProfile(profile.id);
    showToast(tr("Imported '%1' from file").arg(profile.config.name));
    return {{u"ok"_s, true}, {u"id"_s, profile.id}, {u"name"_s, profile.config.name}};
}

QVariantMap AppController::importFromClipboard(const QString& group) {
    const QClipboard* cb = QGuiApplication::clipboard();
    if (!cb) {
        return {{u"ok"_s, false}, {u"error"_s, tr("Clipboard unavailable")}};
    }
    const QImage img = cb->image();
    const QString text = cb->text();
    if (!img.isNull()) {
        auto res = core::ConfigImporter::importFromQrImage(img);
        if (res) {
            const auto profile = m_profileManager.addProfile(res->config, group);
            if (!m_profileManager.lastSaveError().isEmpty()) {
                showToast(m_profileManager.lastSaveError(), true);
                return {{u"ok"_s, false}, {u"error"_s, m_profileManager.lastSaveError()}};
            }
            selectProfile(profile.id);
            showToast(tr("Decoded QR from clipboard: '%1'").arg(profile.config.name));
            return {{u"ok"_s, true}, {u"id"_s, profile.id}};
        }
        if (text.trimmed().isEmpty()) {
            showToast(res.error(), true);
            return {{u"ok"_s, false}, {u"error"_s, res.error()}};
        }
    }
    return importFromText(text, group);
}

QString AppController::createBlankProfile(const QString& name) {
    auto kp = crypto::generateKeyPair();
    protocol::TunnelConfig cfg;
    cfg.name = name.trimmed().isEmpty() ? tr("New AmneziaWG Tunnel") : name.trimmed();
    cfg.iface.privateKey = kp ? kp->privateKeyB64 : QString{};
    cfg.iface.addresses = {u"10.8.1.2/32"_s};
    cfg.iface.dnsServers = {u"1.1.1.1"_s};
    cfg.iface.mtu = 1376;
    cfg.iface.obfuscation = protocol::generateRandomizedParams(protocol::ProtocolVersion::Awg20);
    cfg.peer.endpointPort = 55424;
    cfg.peer.allowedIps = {u"0.0.0.0/0"_s, u"::/0"_s};
    cfg.peer.persistentKeepalive = u"25"_s;

    const auto p = m_profileManager.addProfile(cfg);
    if (!m_profileManager.lastSaveError().isEmpty()) {
        showToast(m_profileManager.lastSaveError(), true);
        return {};
    }
    selectProfile(p.id);
    showToast(tr("Created '%1'").arg(p.config.name));
    return p.id;
}

QString AppController::createSampleLabProfile() {
    const auto p = m_profileManager.createSampleLabProfile();
    if (!m_profileManager.lastSaveError().isEmpty()) {
        showToast(m_profileManager.lastSaveError(), true);
        return {};
    }
    selectProfile(p.id);
    showToast(tr("Created sample AWG 3.1 Lab profile"));
    return p.id;
}

void AppController::deleteProfile(const QString& id) {
    if (id == activeProfileId() && m_connectionManager->isConnectedOrBusy()) {
        disconnectTunnel();
    }
    if (m_profileManager.removeProfile(id)) {
        ensureSelectedProfileValid();
        showToast(tr("Profile removed"));
    } else if (!m_profileManager.lastSaveError().isEmpty()) {
        showToast(m_profileManager.lastSaveError(), true);
    }
}

QString AppController::duplicateProfile(const QString& id) {
    if (auto copy = m_profileManager.duplicateProfile(id)) {
        selectProfile(copy->id);
        showToast(tr("Duplicated '%1'").arg(copy->config.name));
        return copy->id;
    }
    if (!m_profileManager.lastSaveError().isEmpty()) {
        showToast(m_profileManager.lastSaveError(), true);
    }
    return {};
}

void AppController::toggleFavorite(const QString& id) {
    m_profileManager.toggleFavorite(id);
    if (!m_profileManager.lastSaveError().isEmpty()) {
        showToast(m_profileManager.lastSaveError(), true);
    }
}

void AppController::toggleFailover(const QString& id) {
    m_profileManager.toggleFailoverMember(id);
    if (!m_profileManager.lastSaveError().isEmpty()) {
        showToast(m_profileManager.lastSaveError(), true);
    }
}

QVariantMap AppController::configToEditorMap(const core::TunnelProfile& profile) {
    const auto& c = profile.config;
    const auto& o = c.iface.obfuscation;
    QString derivedPub;
    if (auto pub = crypto::derivePublicKey(c.iface.privateKey)) {
        derivedPub = *pub;
    }
    return QVariantMap{
        {u"id"_s, profile.id},
        {u"name"_s, c.name},
        {u"group"_s, profile.group},
        {u"notes"_s, profile.notes},
        {u"privateKey"_s, c.iface.privateKey},
        {u"derivedPublicKey"_s, derivedPub},
        {u"addresses"_s, c.iface.addresses.join(u", "_s)},
        {u"dns"_s, c.iface.dnsServers.join(u", "_s)},
        {u"mtu"_s, QString::number(c.iface.mtu)},
        {u"listenPort"_s, c.iface.listenPort ? QString::number(*c.iface.listenPort) : QString{}},
        {u"table"_s, c.iface.table},
        {u"publicKey"_s, c.peer.publicKey},
        {u"presharedKey"_s, c.peer.presharedKey},
        {u"endpointHost"_s, c.peer.endpointHost},
        {u"endpointPort"_s, QString::number(c.peer.endpointPort)},
        {u"allowedIps"_s, c.peer.allowedIps.join(u", "_s)},
        {u"persistentKeepalive"_s, c.peer.persistentKeepalive},
        {u"jc"_s, o.jc ? QString::number(*o.jc) : QString{}},
        {u"jmin"_s, o.jmin ? QString::number(*o.jmin) : QString{}},
        {u"jmax"_s, o.jmax ? QString::number(*o.jmax) : QString{}},
        {u"s1"_s, o.s1 ? QString::number(*o.s1) : QString{}},
        {u"s2"_s, o.s2 ? QString::number(*o.s2) : QString{}},
        {u"s3"_s, o.s3 ? QString::number(*o.s3) : QString{}},
        {u"s4"_s, o.s4 ? QString::number(*o.s4) : QString{}},
        {u"h1"_s, o.h1},
        {u"h2"_s, o.h2},
        {u"h3"_s, o.h3},
        {u"h4"_s, o.h4},
        {u"i1"_s, o.i1},
        {u"i2"_s, o.i2},
        {u"i3"_s, o.i3},
        {u"i4"_s, o.i4},
        {u"i5"_s, o.i5},
        {u"headerProtectionKey"_s, o.headerProtectionKey},
        {u"contentPaddingAddition"_s, o.contentPaddingAddition},
        {u"rekeyAfterTime"_s, o.rekeyAfterTime},
        {u"rekeyTimeout"_s, o.rekeyTimeout},
        {u"rejectAfterTime"_s, o.rejectAfterTime},
        {u"keepaliveTimeout"_s, o.keepaliveTimeout},
        {u"maxHandshakeAttempts"_s, o.maxHandshakeAttempts},
        {u"randomTrailers"_s, protocol::parseBoolFlag(o.randomTrailers)},
        {u"disableCookies"_s, protocol::parseBoolFlag(o.disableCookies)},
    };
}

protocol::TunnelConfig AppController::editorMapToConfig(
    const QVariantMap& m,
    const protocol::TunnelConfig* base,
    QStringList* parseErrors) {
    protocol::TunnelConfig c = base ? *base : protocol::TunnelConfig{};
    c.name = m.value(u"name"_s).toString().trimmed();
    c.iface.privateKey = m.value(u"privateKey"_s).toString().trimmed();
    c.iface.addresses = splitListField(m.value(u"addresses"_s).toString());
    c.iface.dnsServers = splitListField(m.value(u"dns"_s).toString());

    const QString mtuStr = m.value(u"mtu"_s).toString().trimmed();
    if (mtuStr.isEmpty()) {
        c.iface.mtu = 0;
        if (parseErrors) {
            parseErrors->append(u"MTU: value is required (576..65535)"_s);
        }
    } else {
        bool okMtu = false;
        const int parsedMtu = mtuStr.toInt(&okMtu);
        if (!okMtu) {
            c.iface.mtu = 0;
            if (parseErrors) {
                parseErrors->append(u"MTU: invalid integer '%1'"_s.arg(mtuStr));
            }
        } else {
            c.iface.mtu = parsedMtu;
        }
    }

    if (m.contains(u"listenPort"_s)) {
        const QString lpStr = m.value(u"listenPort"_s).toString().trimmed();
        if (lpStr.isEmpty()) {
            c.iface.listenPort.reset();
        } else {
            bool okLp = false;
            const uint lp = lpStr.toUInt(&okLp);
            if (!okLp || lp > 65535U) {
                if (parseErrors) {
                    parseErrors->append(u"ListenPort: invalid port '%1'"_s.arg(lpStr));
                }
            } else {
                c.iface.listenPort = static_cast<uint16_t>(lp);
            }
        }
    }
    if (m.contains(u"table"_s)) {
        c.iface.table = m.value(u"table"_s).toString().trimmed();
    }

    c.peer.publicKey = m.value(u"publicKey"_s).toString().trimmed();
    c.peer.presharedKey = m.value(u"presharedKey"_s).toString().trimmed();
    c.peer.endpointHost = m.value(u"endpointHost"_s).toString().trimmed();

    const QString portStr = m.value(u"endpointPort"_s).toString().trimmed();
    if (portStr.isEmpty()) {
        c.peer.endpointPort = 0;
    } else {
        bool okPort = false;
        const uint pVal = portStr.toUInt(&okPort);
        if (!okPort || pVal == 0U || pVal > 65535U) {
            c.peer.endpointPort = 0;
            if (parseErrors) {
                parseErrors->append(u"Endpoint: port must be in 1..65535 (got '%1')"_s.arg(portStr));
            }
        } else {
            c.peer.endpointPort = static_cast<uint16_t>(pVal);
        }
    }

    c.peer.allowedIps = splitListField(m.value(u"allowedIps"_s).toString());
    c.peer.persistentKeepalive = m.value(u"persistentKeepalive"_s).toString().trimmed();

    auto& o = c.iface.obfuscation;
    o.jc = optUintFromMap(m, u"jc"_s, u"Jc"_s, parseErrors);
    o.jmin = optUintFromMap(m, u"jmin"_s, u"Jmin"_s, parseErrors);
    o.jmax = optUintFromMap(m, u"jmax"_s, u"Jmax"_s, parseErrors);
    o.s1 = optUintFromMap(m, u"s1"_s, u"S1"_s, parseErrors);
    o.s2 = optUintFromMap(m, u"s2"_s, u"S2"_s, parseErrors);
    o.s3 = optUintFromMap(m, u"s3"_s, u"S3"_s, parseErrors);
    o.s4 = optUintFromMap(m, u"s4"_s, u"S4"_s, parseErrors);
    o.h1 = m.value(u"h1"_s).toString().trimmed();
    o.h2 = m.value(u"h2"_s).toString().trimmed();
    o.h3 = m.value(u"h3"_s).toString().trimmed();
    o.h4 = m.value(u"h4"_s).toString().trimmed();
    o.i1 = m.value(u"i1"_s).toString().trimmed();
    o.i2 = m.value(u"i2"_s).toString().trimmed();
    o.i3 = m.value(u"i3"_s).toString().trimmed();
    o.i4 = m.value(u"i4"_s).toString().trimmed();
    o.i5 = m.value(u"i5"_s).toString().trimmed();
    o.headerProtectionKey = m.value(u"headerProtectionKey"_s).toString().trimmed();
    o.contentPaddingAddition = m.value(u"contentPaddingAddition"_s).toString().trimmed();
    o.rekeyAfterTime = m.value(u"rekeyAfterTime"_s).toString().trimmed();
    o.rekeyTimeout = m.value(u"rekeyTimeout"_s).toString().trimmed();
    o.rejectAfterTime = m.value(u"rejectAfterTime"_s).toString().trimmed();
    o.keepaliveTimeout = m.value(u"keepaliveTimeout"_s).toString().trimmed();
    o.maxHandshakeAttempts = m.value(u"maxHandshakeAttempts"_s).toString().trimmed();
    o.randomTrailers = m.value(u"randomTrailers"_s).toBool() ? u"on"_s : QString{};
    o.disableCookies = m.value(u"disableCookies"_s).toBool() ? u"on"_s : QString{};
    return c;
}

QVariantMap AppController::getProfileEditorData(const QString& id) const {
    if (const auto* p = m_profileManager.findPtrById(id)) {
        return configToEditorMap(*p);
    }
    return {};
}

QVariantMap AppController::saveProfileEditorData(const QString& id, const QVariantMap& data) {
    auto existing = m_profileManager.findById(id);
    if (!existing) {
        return {{u"ok"_s, false}, {u"error"_s, tr("Profile not found")}};
    }

    QStringList parseErrors;
    existing->config = editorMapToConfig(data, &existing->config, &parseErrors);
    if (existing->config.name.isEmpty()) {
        existing->config.name = existing->config.peer.endpointHost.isEmpty()
            ? tr("Unnamed Tunnel")
            : existing->config.peer.endpointHost;
    }
    if (const QString grp = data.value(u"group"_s).toString().trimmed(); !grp.isEmpty()) {
        existing->group = grp;
    }
    existing->notes = data.value(u"notes"_s).toString();

    const auto report = existing->config.validate();
    const bool allValid = report.valid && parseErrors.isEmpty();
    if (auto res = m_profileManager.updateProfile(*existing); !res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }

    emit selectedProfileMetaChanged();
    if (!allValid) {
        showToast(tr("Saved with validation warnings/errors"), true);
    } else if (id == activeProfileId() && isConnected()) {
        showToast(tr("Saved '%1' — reconnect tunnel to apply changes").arg(existing->config.name));
    } else {
        showToast(tr("Saved '%1'").arg(existing->config.name));
    }
    return {{u"ok"_s, true}, {u"valid"_s, allValid}};
}

QVariantMap AppController::validateEditorData(const QVariantMap& data) const {
    QStringList parseErrors;
    const auto cfg = editorMapToConfig(data, nullptr, &parseErrors);
    const auto rep = cfg.validate();
    QStringList errors = parseErrors;
    errors.append(rep.errorMessages());
    errors.removeDuplicates();
    return QVariantMap{
        {u"valid"_s, rep.valid && parseErrors.isEmpty()},
        {u"versionTag"_s, protocol::versionToTag(rep.detectedVersion)},
        {u"versionDisplay"_s, protocol::versionToDisplay(rep.detectedVersion)},
        {u"errors"_s, errors},
        {u"warnings"_s, rep.warningMessages()},
        {u"initBytes"_s, rep.anatomy.initBytes},
        {u"responseBytes"_s, rep.anatomy.responseBytes},
        {u"cookieBytes"_s, rep.anatomy.cookieBytes},
        {u"transportBytes"_s, rep.anatomy.transportOverheadBytes},
        {u"maxPaddingBytes"_s, rep.anatomy.maxPaddingBytes},
        {u"recommendedMtu"_s, rep.anatomy.recommendedMtu},
        {u"hasCollision"_s, rep.anatomy.hasSizeCollision},
    };
}

QVariantMap AppController::applyPresetToEditor(const QString& presetId, const QVariantMap& current) const {
    QVariantMap out = current;
    for (const auto& preset : protocol::builtinPresets()) {
        if (preset.id != presetId) {
            continue;
        }
        core::TunnelProfile tmp;
        tmp.id = current.value(u"id"_s).toString();
        tmp.group = current.value(u"group"_s).toString();
        tmp.notes = current.value(u"notes"_s).toString();
        tmp.config = editorMapToConfig(current);
        tmp.config.iface.obfuscation = preset.params;
        if (preset.version == protocol::ProtocolVersion::Awg31
            && tmp.config.iface.obfuscation.headerProtectionKey.isEmpty()) {
            if (auto hpk = crypto::generateRandomKey32B64()) {
                tmp.config.iface.obfuscation.headerProtectionKey = *hpk;
            }
        }
        tmp.config.iface.mtu = preset.recommendedMtu;
        tmp.config.peer.persistentKeepalive = preset.keepalive;
        out = configToEditorMap(tmp);
        break;
    }
    return out;
}

QVariantMap AppController::randomizeEditorObfuscation(int targetVersion, const QVariantMap& current) const {
    const auto ver = (targetVersion >= 0 && targetVersion <= 4)
        ? static_cast<protocol::ProtocolVersion>(targetVersion)
        : protocol::ProtocolVersion::Awg31;

    core::TunnelProfile tmp;
    tmp.id = current.value(u"id"_s).toString();
    tmp.group = current.value(u"group"_s).toString();
    tmp.notes = current.value(u"notes"_s).toString();
    tmp.config = editorMapToConfig(current);
    tmp.config.iface.obfuscation = protocol::generateRandomizedParams(ver);
    tmp.config.iface.mtu = tmp.config.computePacketAnatomy().recommendedMtu;
    if (ver == protocol::ProtocolVersion::Awg31) {
        tmp.config.peer.persistentKeepalive = u"25-35"_s;
    }
    return configToEditorMap(tmp);
}

QVariantMap AppController::inspectCps(const QString& expression) const {
    const auto res = protocol::inspectCpsSignature(expression);
    return QVariantMap{
        {u"valid"_s, res.valid},
        {u"bytes"_s, res.estimatedBytes},
        {u"tokens"_s, res.tokenCount},
        {u"error"_s, res.error},
    };
}

QVariantMap AppController::generateKeyPair() const {
    auto kp = crypto::generateKeyPair();
    if (!kp) {
        return {{u"ok"_s, false}, {u"error"_s, kp.error()}};
    }
    return {
        {u"ok"_s, true},
        {u"privateKey"_s, kp->privateKeyB64},
        {u"publicKey"_s, kp->publicKeyB64},
        {u"fingerprint"_s, crypto::keyFingerprint(kp->publicKeyB64)},
    };
}

QVariantMap AppController::derivePublicKey(const QString& privateKey) const {
    auto pub = crypto::derivePublicKey(privateKey);
    if (!pub) {
        return {{u"ok"_s, false}, {u"error"_s, pub.error()}};
    }
    return {
        {u"ok"_s, true},
        {u"publicKey"_s, *pub},
        {u"fingerprint"_s, crypto::keyFingerprint(*pub)},
    };
}

QString AppController::generateRandomKey32() const {
    auto k = crypto::generateRandomKey32B64();
    if (!k) {
        log::warning(u"Crypto"_s, k.error());
        return {};
    }
    return *k;
}

QString AppController::exportConfText(const QString& id) const {
    if (const auto* p = m_profileManager.findPtrById(id)) {
        return protocol::serializeWgConf(p->config);
    }
    return {};
}

QString AppController::exportVpnUri(const QString& id) const {
    if (const auto* p = m_profileManager.findPtrById(id)) {
        if (auto uri = protocol::encodeVpnUri(p->config)) {
            return *uri;
        }
    }
    return {};
}

QString AppController::exportQrDataUrl(const QString& id, bool asVpnUri) const {
    const QVariantMap res = exportQrPayload(id, asVpnUri);
    return res.value(u"qrDataUrl"_s).toString();
}

QVariantMap AppController::exportQrPayload(const QString& id, bool asVpnUri) const {
    const auto* p = m_profileManager.findPtrById(id);
    if (!p) {
        return {{u"ok"_s, false}, {u"error"_s, tr("Profile not found")}};
    }
    QString payload;
    if (asVpnUri) {
        auto uri = protocol::encodeVpnUri(p->config);
        if (!uri) {
            return {{u"ok"_s, false}, {u"error"_s, uri.error()}};
        }
        payload = *uri;
    } else {
        payload = protocol::serializeWgConf(p->config);
    }

    auto singleQr = core::QrCodec::encodePngDataUrl(payload, 8, 4);
    if (singleQr) {
        return {
            {u"ok"_s, true},
            {u"payload"_s, payload},
            {u"qrDataUrl"_s, *singleQr},
            {u"qrPages"_s, QStringList{*singleQr}},
            {u"error"_s, QString{}},
        };
    }

    // Fall back to Amnezia multi-part QR paging when single QR capacity is exceeded
    if (asVpnUri) {
        if (auto multi = core::QrCodec::encodeMultiPartDataUrls(p->config, 8, 4, 850);
            multi && !multi->isEmpty()) {
            return {
                {u"ok"_s, true},
                {u"payload"_s, payload},
                {u"qrDataUrl"_s, multi->first()},
                {u"qrPages"_s, *multi},
                {u"error"_s, QString{}},
            };
        }
    }

    return {
        {u"ok"_s, false},
        {u"payload"_s, payload},
        {u"qrDataUrl"_s, QString{}},
        {u"qrPages"_s, QStringList{}},
        {u"error"_s, singleQr.error()},
    };
}

bool AppController::exportConfToFile(const QString& id, const QUrl& fileUrl) {
    const auto* p = m_profileManager.findPtrById(id);
    if (!p) return false;
    const QString path = fileUrlToLocalPath(fileUrl);
    auto res = core::ConfigImporter::exportToConfFile(p->config, path);
    if (!res) {
        showToast(res.error(), true);
        return false;
    }
    showToast(tr("Exported .conf to %1").arg(path));
    return true;
}

bool AppController::exportQrPngToFile(const QString& id, bool asVpnUri, const QUrl& fileUrl) {
    const auto* p = m_profileManager.findPtrById(id);
    if (!p) return false;
    const QString path = fileUrlToLocalPath(fileUrl);
    auto res = core::ConfigImporter::exportToQrPngFile(p->config, asVpnUri, path);
    if (!res) {
        showToast(res.error(), true);
        return false;
    }
    showToast(tr("Saved QR PNG to %1").arg(path));
    return true;
}

void AppController::copyToClipboard(const QString& text, const QString& label) {
    if (QClipboard* cb = QGuiApplication::clipboard()) {
        cb->setText(text);
        showToast(label.isEmpty() ? tr("Copied") : label);
    }
}

void AppController::copySecretToClipboard(const QString& text, const QString& label) {
    if (text.isEmpty()) {
        return;
    }
    if (QClipboard* cb = QGuiApplication::clipboard()) {
        auto* mime = new QMimeData();
        mime->setText(text);
        // Hint Linux clipboard managers (Klipper, CopyQ, cliphist) not to persist private keys in history
        mime->setData(u"x-kde-passwordManagerHint"_s, QByteArrayLiteral("secret"));
        mime->setData(u"application/x-qt-secret"_s, QByteArrayLiteral("1"));
        cb->setMimeData(mime);
        m_lastSecretClipboardText = text;
        m_clipboardClearTimer.start(45000);
        showToast(label.isEmpty() ? tr("Copied secret (auto-clears in 45s)") : label);
    }
}

bool AppController::addSplitCidr(const QString& cidr) {
    auto parsed = net::parsePrefix(cidr);
    if (!parsed) {
        showToast(parsed.error(), true);
        return false;
    }
    const QString canonical = parsed->toString();
    if (!m_settings.splitTunnel.cidrs.contains(canonical)) {
        m_settings.splitTunnel.cidrs.append(canonical);
        if (m_settings.splitTunnel.mode == ipc::SplitTunnelMode::AllTraffic) {
            m_settings.splitTunnel.mode = ipc::SplitTunnelMode::ExcludeListed;
        }
        commitSplitTunnelChange();
    }
    return true;
}

void AppController::removeSplitCidr(const QString& cidr) {
    if (m_settings.splitTunnel.cidrs.removeAll(cidr) > 0) {
        commitSplitTunnelChange();
    }
}

bool AppController::addSplitDomain(const QString& domain) {
    const QString cleaned = domain.trimmed().toLower();
    if (!isValidDomainName(cleaned)) {
        showToast(tr("Enter a valid domain name (e.g. example.com)"), true);
        return false;
    }
    if (!m_settings.splitTunnel.domains.contains(cleaned)) {
        m_settings.splitTunnel.domains.append(cleaned);
        if (m_settings.splitTunnel.mode == ipc::SplitTunnelMode::AllTraffic) {
            m_settings.splitTunnel.mode = ipc::SplitTunnelMode::ExcludeListed;
        }
        commitSplitTunnelChange();
    }
    return true;
}

void AppController::removeSplitDomain(const QString& domain) {
    if (m_settings.splitTunnel.domains.removeAll(domain) > 0) {
        commitSplitTunnelChange();
    }
}

void AppController::updateActiveProcessFlagsInPlace() {
    bool changed = false;
    for (QVariant& item : m_activeProcesses) {
        QVariantMap map = item.toMap();
        const QString path = map.value(u"path"_s).toString();
        const bool nowExcluded = m_settings.splitTunnel.excludedApps.contains(path);
        if (map.value(u"excluded"_s).toBool() != nowExcluded) {
            map.insert(u"excluded"_s, nowExcluded);
            item = map;
            changed = true;
        }
    }
    if (changed) {
        emit activeProcessesChanged();
    }
}

bool AppController::addExcludedApp(const QString& executablePath) {
    QString norm = sys::normalizeExecutablePath(executablePath);
    if (norm.isEmpty() || !norm.startsWith(u'/')) {
        showToast(tr("Enter an absolute executable path (e.g. /usr/bin/firefox)"), true);
        return false;
    }
    // Canonicalize symlink paths (e.g. /usr/bin/firefox -> /usr/lib/firefox/firefox) so ProcessPicker matches
    const QString canon = QFileInfo(norm).canonicalFilePath();
    if (!canon.isEmpty() && canon.startsWith(u'/')) {
        norm = canon;
    }
    if (!m_settings.splitTunnel.excludedApps.contains(norm)) {
        m_settings.splitTunnel.excludedApps.append(norm);
        if (m_settings.splitTunnel.mode == ipc::SplitTunnelMode::AllTraffic) {
            m_settings.splitTunnel.mode = ipc::SplitTunnelMode::ExcludeListed;
        }
        commitSplitTunnelChange();
        updateActiveProcessFlagsInPlace();
        const QString base = QFileInfo(norm).fileName();
        showToast(m_settings.splitTunnel.mode == ipc::SplitTunnelMode::IncludeOnly
                      ? tr("Added app to VPN list: %1").arg(base)
                      : tr("Excluded application: %1").arg(base));
    }
    return true;
}

bool AppController::addExcludedAppUrl(const QUrl& fileUrl) {
    return addExcludedApp(fileUrlToLocalPath(fileUrl));
}

void AppController::removeExcludedApp(const QString& executablePath) {
    const QString norm = sys::normalizeExecutablePath(executablePath);
    const QString canon = QFileInfo(norm).canonicalFilePath();
    int removed = m_settings.splitTunnel.excludedApps.removeAll(norm);
    if (!canon.isEmpty() && canon != norm) {
        removed += m_settings.splitTunnel.excludedApps.removeAll(canon);
    }
    if (removed > 0) {
        commitSplitTunnelChange();
        updateActiveProcessFlagsInPlace();
    }
}

void AppController::toggleExcludedApp(const QString& executablePath) {
    const QString norm = sys::normalizeExecutablePath(executablePath);
    const QString canon = QFileInfo(norm).canonicalFilePath();
    const bool present = m_settings.splitTunnel.excludedApps.contains(norm)
        || (!canon.isEmpty() && m_settings.splitTunnel.excludedApps.contains(canon));
    if (present) {
        removeExcludedApp(norm);
    } else {
        (void)addExcludedApp(norm);
    }
}

void AppController::refreshActiveProcesses() {
    const auto groups = sys::scanActiveProcesses(true);
    m_activeProcesses = buildActiveProcessesVariant(groups, m_settings.splitTunnel.excludedApps);
    emit activeProcessesChanged();
}

void AppController::refreshActiveProcessesAsync() {
    if (m_processScanInFlight) {
        return;
    }
    m_processScanInFlight = true;
    QPointer<AppController> guard(this);
    (void)QtConcurrent::run([guard] {
        auto groups = sys::scanActiveProcesses(true);
        if (!guard) {
            return;
        }
        QMetaObject::invokeMethod(
            guard,
            [guard, groups = std::move(groups)] {
                if (!guard) {
                    return;
                }
                guard->m_processScanInFlight = false;
                guard->m_activeProcesses = buildActiveProcessesVariant(
                    groups, guard->m_settings.splitTunnel.excludedApps);
                emit guard->activeProcessesChanged();
            },
            Qt::QueuedConnection);
    });
}

bool AppController::addSplitAppCgroup(const QString& cgroupPath) {
    const QString sanitized = ipc::sanitizeCgroupRelPath(cgroupPath);
    if (sanitized.isEmpty()) {
        showToast(tr("Enter a valid cgroup v2 slice/unit path"), true);
        return false;
    }
    if (!m_settings.splitTunnel.appCgroups.contains(sanitized)) {
        m_settings.splitTunnel.appCgroups.append(sanitized);
        if (m_settings.splitTunnel.mode == ipc::SplitTunnelMode::AllTraffic) {
            m_settings.splitTunnel.mode = ipc::SplitTunnelMode::ExcludeListed;
        }
        commitSplitTunnelChange();
    }
    return true;
}

void AppController::removeSplitAppCgroup(const QString& cgroupPath) {
    if (m_settings.splitTunnel.appCgroups.removeAll(cgroupPath) > 0) {
        commitSplitTunnelChange();
    }
}

void AppController::addLanBypassCidrs() {
    if (m_settings.splitTunnel.mode == ipc::SplitTunnelMode::IncludeOnly) {
        showToast(tr("LAN ranges are already kept direct via the LAN bypass toggle in Include Only mode"), true);
        return;
    }
    for (const QString& c : {u"10.0.0.0/8"_s, u"172.16.0.0/12"_s, u"192.168.0.0/16"_s}) {
        if (!m_settings.splitTunnel.cidrs.contains(c)) {
            m_settings.splitTunnel.cidrs.append(c);
        }
    }
    if (m_settings.splitTunnel.mode == ipc::SplitTunnelMode::AllTraffic) {
        m_settings.splitTunnel.mode = ipc::SplitTunnelMode::ExcludeListed;
    }
    commitSplitTunnelChange();
    showToast(tr("Added RFC1918 private LAN ranges"));
}

QString AppController::previewNftablesScript() const {
    daemon::FirewallContext ctx;
    ctx.tunnelInterface = m_settings.interfaceName;
    const QString targetId = isConnected() && !activeProfileId().isEmpty()
        ? activeProfileId()
        : m_selectedProfileId;
    if (const auto* p = m_profileManager.findPtrById(targetId)) {
        QHostAddress epIp;
        if (epIp.setAddress(p->config.peer.endpointHost.trimmed())) {
            ctx.endpointIp = epIp.toString();
        }
        ctx.endpointPort = p->config.peer.endpointPort;
        ctx.dnsServers = p->config.iface.dnsServers;
        for (const QString& addr : p->config.iface.addresses) {
            if (auto parsed = net::parsePrefix(addr); parsed && parsed->family == net::IpFamily::IPv6) {
                ctx.tunnelHasIpv6 = true;
                break;
            }
        }
    }
    ctx.splitMode = m_settings.splitTunnel.mode;
    ctx.bypassLan = m_settings.splitTunnel.bypassLan;
    if (ctx.splitMode == ipc::SplitTunnelMode::IncludeOnly) {
        ctx.includedCidrs = m_settings.splitTunnel.cidrs;
    } else if (ctx.splitMode == ipc::SplitTunnelMode::ExcludeListed) {
        ctx.excludedCidrs = m_settings.splitTunnel.cidrs;
    }
    ctx.appCgroups = m_settings.splitTunnel.appCgroups;
    ctx.hasProcessSplitCgroup = (ctx.splitMode != ipc::SplitTunnelMode::AllTraffic)
        && !m_settings.splitTunnel.excludedApps.isEmpty();
    ctx.tunnelConnected = isConnected() || !m_settings.killSwitch.strictMode;
    return daemon::FirewallManager::buildNftRuleset(m_settings.killSwitch, ctx);
}

void AppController::runDoctor() {
    m_diagnosticsManager->runEnvironmentDoctor();
}

void AppController::benchmarkProfiles() {
    if (m_benchmarkRunning || m_profileManager.profiles().isEmpty()) return;
    m_benchmarkRunning = true;
    m_benchmarkCompleted = 0;
    m_benchmarkTotal = static_cast<int>(m_profileManager.profiles().size());
    emit diagnosticsChanged();
    m_diagnosticsManager->benchmarkAllProfiles();
}

void AppController::sortOrPingFastest() {
    bool hasAnyMeasured = false;
    for (const auto& p : m_profileManager.profiles()) {
        if (p.lastPingMs >= 0) {
            hasAnyMeasured = true;
            break;
        }
    }
    if (hasAnyMeasured) {
        const bool next = !m_profileModel->sortByPing();
        m_profileModel->setSortByPing(next);
        m_allProfilesModel->setSortByPing(next);
    } else if (!m_benchmarkRunning && !m_profileManager.profiles().isEmpty()) {
        m_sortAfterBenchmark = true;
        benchmarkProfiles();
    }
}

void AppController::probeSingleProfile(const QString& id) {
    if (id.isEmpty()) return;
    m_diagnosticsManager->probeProfileLatency(id);
}

void AppController::checkPublicIp() {
    m_probeRunning = true;
    emit diagnosticsChanged();
    m_diagnosticsManager->checkPublicIpAndDns();
}

QVariantMap AppController::unlockVault(const QString& passphrase, bool showToastOnError) {
    auto res = m_profileManager.unlock(passphrase);
    if (!res) {
        if (showToastOnError) {
            showToast(res.error(), true);
        }
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    ensureSelectedProfileValid();
    emit selectedProfileIdChanged();
    emit selectedProfileMetaChanged();
    emit selectedProfileChanged();
    showToast(tr("Vault unlocked"));
    return {{u"ok"_s, true}};
}

void AppController::lockVault() {
    if (m_profileManager.lock()) {
        emit vaultStateChanged();
        showToast(tr("Vault locked"));
    }
}

QVariantMap AppController::backupAndResetCorruptedVault() {
    auto res = m_profileManager.backupAndResetVault();
    if (!res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    ensureSelectedProfileValid();
    emit vaultStateChanged();
    showToast(tr("Backed up unreadable vault to vault.lthv.bak and created a fresh vault"));
    return {{u"ok"_s, true}};
}

QVariantMap AppController::setVaultPassphrase(const QString& passphrase) {
    auto res = m_profileManager.setMasterPassphrase(passphrase);
    if (!res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    showToast(tr("Master passphrase enabled (Argon2id + XChaCha20-Poly1305)"));
    return {{u"ok"_s, true}};
}

QVariantMap AppController::clearVaultPassphrase() {
    auto res = m_profileManager.clearMasterPassphrase();
    if (!res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    showToast(tr("Switched vault to machine-bound encryption"));
    return {{u"ok"_s, true}};
}

QVariantMap AppController::exportVaultBackup(const QUrl& fileUrl, const QString& passphrase) {
    const QString path = fileUrlToLocalPath(fileUrl);
    auto res = m_profileManager.exportEncryptedBackup(path, passphrase);
    if (!res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    showToast(tr("Encrypted backup saved"));
    return {{u"ok"_s, true}};
}

QVariantMap AppController::importVaultBackup(const QUrl& fileUrl, const QString& passphrase) {
    const QString path = fileUrlToLocalPath(fileUrl);
    auto res = m_profileManager.importEncryptedBackup(path, passphrase);
    if (!res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    showToast(tr("Imported %1 profile(s) from encrypted backup").arg(*res));
    return {{u"ok"_s, true}, {u"count"_s, *res}};
}

void AppController::copyLogsToClipboard() {
    copyToClipboard(log::Logger::instance().exportFormatted(), tr("Redacted logs copied"));
}

bool AppController::exportLogsToFile(const QUrl& fileUrl) {
    const QString path = fileUrlToLocalPath(fileUrl);
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        showToast(tr("Failed to write logs to %1").arg(path), true);
        return false;
    }
    f.write(log::Logger::instance().exportFormatted().toUtf8());
    const bool ok = f.commit();
    showToast(ok ? tr("Redacted logs saved") : tr("Failed saving logs"), !ok);
    return ok;
}

void AppController::clearLogs() {
    m_logModel->clear();
    showToast(tr("Logs cleared"));
}

void AppController::showToast(const QString& msg, bool isError) {
    m_toastMessage = msg;
    m_toastIsError = isError;
    emit toastChanged();
    m_toastTimer.start(isError ? 4500 : 2800);
}

} // namespace ui
} // namespace lethe
