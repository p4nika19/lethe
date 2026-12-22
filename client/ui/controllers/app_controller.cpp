#include "client/ui/controllers/app_controller.h"

#include "client/core/import_export/config_importer.h"
#include "client/core/import_export/qr_codec.h"
#include "common/crypto/keys.h"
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
#include <QGuiApplication>
#include <QImage>
#include <QLocale>
#include <QProcess>
#include <QQmlEngine>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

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

std::optional<uint32_t> optUintFromMap(const QVariantMap& m, const QString& key) {
    const QString s = m.value(key).toString().trimmed();
    if (s.isEmpty()) {
        return std::nullopt;
    }
    bool ok = false;
    const qulonglong v = s.toULongLong(&ok);
    if (!ok || v > 0xFFFFFFFFULL) {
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

} // namespace

AppController::AppController(QObject* parent) : QObject(parent) {
    m_settings = core::AppSettings::load();

    m_connectionManager = std::make_unique<core::ConnectionManager>(
        &m_daemonClient, &m_profileManager, &m_settings, this);
    m_diagnosticsManager = std::make_unique<core::DiagnosticsManager>(
        &m_daemonClient, &m_profileManager, this);

    m_profileModel = std::make_unique<ProfileListModel>(&m_profileManager, this);
    m_logModel = std::make_unique<LogListModel>(this);

    m_toastTimer.setSingleShot(true);
    connect(&m_toastTimer, &QTimer::timeout, this, [this]() {
        m_toastMessage.clear();
        emit toastChanged();
    });

    connect(&m_clockTimer, &QTimer::timeout, this, [this]() {
        if (isConnected()) {
            emit telemetryChanged();
        }
    });
    m_clockTimer.start(1000);

    m_elevationPollTimer.setInterval(200);
    connect(&m_elevationPollTimer, &QTimer::timeout, this, [this]() {
        ++m_elevationPollAttempts;
        if (m_daemonClient.connectToSocket(ipc::systemDaemonSocketPath(), 150)) {
            m_elevationPollTimer.stop();
            m_elevatingDaemon = false;
            m_daemonMode = DaemonMode::System;
            m_daemonPrivileged = true;
            if (m_embeddedServer) {
                m_embeddedServer->stop();
                m_embeddedServer.reset();
                m_embeddedDaemon.reset();
            }
            emit daemonStateChanged();
            runDoctor();
            showToast(tr("Privileged lethed service connected"));
            const QString pending = m_pendingConnectProfileId;
            m_pendingConnectProfileId.clear();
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

    connect(&m_profileManager, &core::ProfileManager::profilesChanged, this, [this]() {
        ensureSelectedProfileValid();
        emit selectedProfileChanged();
    });
    connect(&m_profileManager, &core::ProfileManager::lockStateChanged, this, [this]() {
        emit vaultStateChanged();
    });

    connect(&m_daemonClient, &core::DaemonClient::connectionChanged, this, [this]() {
        emit daemonStateChanged();
    });

    connect(m_connectionManager.get(), &core::ConnectionManager::telemetryChanged, this,
            [this](const ipc::TelemetrySnapshot& snap) {
                m_profileModel->setActiveProfileId(
                    snap.state == ipc::TunnelState::Disconnected ? QString{} : snap.activeProfileId);
                emit telemetryChanged();
            });
    connect(m_connectionManager.get(), &core::ConnectionManager::trafficHistoryUpdated,
            this, &AppController::trafficHistoryChanged);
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
                    emit selectedProfileChanged();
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
                }
                emit diagnosticsChanged();
                showToast(tr("Ping complete: %1/%2 reachable").arg(reachable).arg(total));
            });
    connect(m_diagnosticsManager.get(), &core::DiagnosticsManager::networkProbeReady,
            this, [this](const core::NetworkProbeResult& res) {
                m_probeRunning = false;
                m_publicIp = res.publicIpv4.isEmpty()
                    ? (res.error.isEmpty() ? u"—"_s : tr("Unavailable"))
                    : res.publicIpv4;
                m_dnsProbeText = res.dnsResolvedOk
                    ? tr("Resolved in %1 ms").arg(res.dnsLatencyMs)
                    : tr("DNS lookup pending/failed");
                emit diagnosticsChanged();
            });
}

AppController::~AppController() {
    m_elevationPollTimer.stop();
    m_daemonClient.disconnectFromDaemon();
    if (m_pkexecProcess && m_pkexecProcess->state() != QProcess::NotRunning) {
        // Avoid blocking shutdown on a SUID pkexec dialog child process
        m_pkexecProcess->disconnect();
        m_pkexecProcess->setParent(nullptr);
        (void)m_pkexecProcess.release();
    }
    if (m_translatorInstalled) {
        QCoreApplication::removeTranslator(&m_translator);
        m_translatorInstalled = false;
    }
    if (m_embeddedServer) {
        m_embeddedServer->stop();
    }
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

    if (wantRu) {
        if (m_translator.load(u":/i18n/lethe_ru.qm"_s)) {
            QCoreApplication::installTranslator(&m_translator);
            m_translatorInstalled = true;
        }
    }

    if (m_dnsProbeText == u"Not tested"_s || m_dnsProbeText == u"Не проверялось"_s) {
        m_dnsProbeText = tr("Not tested");
    }
    rebuildDoctorChecks(m_lastDoctorReport);

    if (m_qmlEngine) {
        m_qmlEngine->retranslate();
    }

    emit languageChanged();
    emit daemonStateChanged();
    emit telemetryChanged();
    emit selectedProfileChanged();
    emit diagnosticsChanged();
    emit settingsChanged();
}

void AppController::rebuildDoctorChecks(const ipc::DoctorReport& report) {
    QVariantList checks;
    for (const auto& c : report.checks) {
        checks.append(QVariantMap{
            {u"name"_s, QCoreApplication::translate("Doctor", c.name.toUtf8().constData())},
            {u"ok"_s, c.ok},
            {u"detail"_s, QCoreApplication::translate("Doctor", c.detail.toUtf8().constData())},
        });
    }
    m_doctorChecks = checks;
    emit diagnosticsChanged();
}

int AppController::languageIndex() const {
    if (m_settings.language == u"ru"_s) return 1;
    if (m_settings.language == u"en"_s) return 2;
    return 0;
}

void AppController::setLanguage(const QString& lang) {
    const QString norm = (lang == u"ru"_s || lang == u"en"_s) ? lang : u"auto"_s;
    if (m_settings.language == norm && m_translatorInstalled == (norm == u"ru"_s)) {
        return;
    }
    m_settings.language = norm;
    (void)m_settings.save();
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
    applyLanguage(m_settings.language);
    m_dnsProbeText = tr("Not tested");
    const QString logDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!logDir.isEmpty()) {
        log::Logger::instance().setLogFilePath(QDir(logDir).filePath(u"logs/lethe.log"_s));
    }

    if (auto res = m_profileManager.load(); !res) {
        log::warning(u"Vault"_s, res.error());
    }

    if (!m_settings.lastProfileId.isEmpty() && m_profileManager.findById(m_settings.lastProfileId)) {
        m_selectedProfileId = m_settings.lastProfileId;
    }
    ensureSelectedProfileValid();

    setupDaemonConnection(headless);
    runDoctor();

    if (!headless && m_settings.connectOnLaunch && !m_selectedProfileId.isEmpty() && !vaultLocked()) {
        connectSelected();
    }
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

void AppController::refreshDaemonPrivileges() {
    if (!m_daemonClient.isConnected()) {
        m_daemonPrivileged = false;
        emit daemonStateChanged();
        return;
    }
    m_daemonClient.sendCommandAsync(u"ping"_s, {}, [this](std::expected<QJsonObject, QString> reply) {
        if (reply) {
            m_daemonPrivileged = reply->value(u"privileged"_s).toBool(false);
        } else {
            m_daemonPrivileged = false;
        }
        emit daemonStateChanged();
    });
}

void AppController::setupDaemonConnection(bool headless) {
    // In headless/test mode, always isolate onto an embedded local daemon so tests never touch a live VPN!
    if (!headless) {
        if (m_daemonClient.connectToSocket(ipc::systemDaemonSocketPath(), 300)) {
            m_daemonMode = DaemonMode::System;
            refreshDaemonPrivileges();
            m_connectionManager->refreshStatus();
            emit daemonStateChanged();
            return;
        }
        if (m_daemonClient.connectToSocket(ipc::userDaemonSocketPath(), 300)) {
            m_daemonMode = DaemonMode::User;
            refreshDaemonPrivileges();
            m_connectionManager->refreshStatus();
            emit daemonStateChanged();
            return;
        }
    }

    // Launch embedded local TunnelDaemon over private Unix socket so IPC, Doctor, and Simulation Mode work seamlessly
    m_embeddedDaemon = std::make_unique<daemon::TunnelDaemon>(this);
    m_embeddedServer = std::make_unique<daemon::DaemonIpcServer>(m_embeddedDaemon.get(), this);

    const QString embeddedSock = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                     .filePath(u"lethe-embedded-%1.sock"_s.arg(::getpid()));
    if (auto started = m_embeddedServer->start(embeddedSock)) {
        if (m_daemonClient.connectToSocket(embeddedSock, 1000)) {
            m_daemonMode = headless ? DaemonMode::EmbeddedHeadless : DaemonMode::Embedded;
            m_daemonPrivileged = (::geteuid() == 0);
            if (!m_daemonPrivileged && !m_settings.simulationMode) {
                log::info(u"Core"_s,
                          u"External lethed service not detected; will request root elevation via pkexec on connect"_s);
            }
        }
    } else {
        m_daemonMode = DaemonMode::Offline;
        m_daemonPrivileged = false;
        log::warning(u"IPC"_s, started.error());
    }
    emit daemonStateChanged();
}

void AppController::startPrivilegedDaemon(const QString& connectProfileIdAfter) {
    // First check if system daemon came online already
    if (m_daemonClient.connectToSocket(ipc::systemDaemonSocketPath(), 250)) {
        m_daemonMode = DaemonMode::System;
        m_daemonPrivileged = true;
        if (m_embeddedServer) {
            m_embeddedServer->stop();
            m_embeddedServer.reset();
            m_embeddedDaemon.reset();
        }
        emit daemonStateChanged();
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

    // Launch pkexec as a direct child QProcess (NOT startDetached):
    // pkexec refuses to run if its parent exited ("Refusing to render service to dead parents.").
    // lethed --daemonize double-forks cleanly once authenticated so pkexec finishes immediately with 0.
    // Detach any timed-out prior pkexec process without blocking the GUI thread
    if (m_pkexecProcess && m_pkexecProcess->state() != QProcess::NotRunning) {
        m_pkexecProcess->disconnect();
        m_pkexecProcess->setParent(nullptr);
        (void)m_pkexecProcess.release();
    }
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
    if (!m_selectedProfileId.isEmpty() && m_profileManager.findById(m_selectedProfileId)) {
        m_profileModel->setSelectedProfileId(m_selectedProfileId);
        return;
    }
    if (!m_profileManager.profiles().isEmpty()) {
        m_selectedProfileId = m_profileManager.profiles().first().id;
    } else {
        m_selectedProfileId.clear();
    }
    m_profileModel->setSelectedProfileId(m_selectedProfileId);
}

QString AppController::appVersion() const {
    return QString::fromLatin1(LETHE_VERSION_STR);
}

void AppController::setTheme(const QString& theme) {
    const QString norm = (theme == u"light"_s) ? u"light"_s : u"dark"_s;
    if (m_settings.theme == norm) {
        return;
    }
    m_settings.theme = norm;
    (void)m_settings.save();
    emit settingsChanged();
}

void AppController::toggleTheme() {
    setTheme(darkMode() ? u"light"_s : u"dark"_s);
}

void AppController::selectProfile(const QString& id) {
    if (m_selectedProfileId == id) {
        return;
    }
    m_selectedProfileId = id;
    m_profileModel->setSelectedProfileId(id);
    m_settings.lastProfileId = id;
    (void)m_settings.save();
    emit selectedProfileChanged();
}

QString AppController::selectedProfileName() const {
    if (auto p = m_profileManager.findById(m_selectedProfileId)) {
        return p->config.name;
    }
    return tr("No tunnel selected");
}

QString AppController::selectedProfileEndpoint() const {
    if (auto p = m_profileManager.findById(m_selectedProfileId)) {
        return p->config.peer.endpointString();
    }
    return u"—"_s;
}

QString AppController::selectedProfileVersion() const {
    if (auto p = m_profileManager.findById(m_selectedProfileId)) {
        return protocol::versionToTag(p->config.detectVersion());
    }
    return u"—"_s;
}

QString AppController::selectedProfileIp() const {
    if (auto p = m_profileManager.findById(m_selectedProfileId)) {
        return p->config.iface.addresses.value(0, u"—"_s);
    }
    return u"—"_s;
}

QString AppController::selectedProfileObfSummary() const {
    auto p = m_profileManager.findById(m_selectedProfileId);
    if (!p) {
        return u"—"_s;
    }
    const auto& o = p->config.iface.obfuscation;
    if (!o.hasAnyAwgParams()) {
        return tr("Standard WireGuard (no obfuscation)");
    }
    QStringList parts;
    if (o.jc) parts.append(u"Jc=%1"_s.arg(*o.jc));
    if (o.s1 || o.s2) parts.append(u"S=%1/%2/%3/%4"_s.arg(o.s1.value_or(0)).arg(o.s2.value_or(0)).arg(o.s3.value_or(0)).arg(o.s4.value_or(0)));
    if (!o.headerProtectionKey.isEmpty()) parts.append(u"HPK"_s);
    if (!o.i1.isEmpty()) parts.append(u"CPS"_s);
    if (protocol::parseBoolFlag(o.randomTrailers)) parts.append(u"Trailers"_s);
    return parts.join(u" · "_s);
}

QString AppController::selectedProfileDns() const {
    if (auto p = m_profileManager.findById(m_selectedProfileId)) {
        return p->config.iface.dnsServers.isEmpty() ? tr("System") : p->config.iface.dnsServers.join(u", "_s);
    }
    return u"—"_s;
}

int AppController::selectedProfileMtu() const {
    if (auto p = m_profileManager.findById(m_selectedProfileId)) {
        return p->config.iface.mtu;
    }
    return 1376;
}

int AppController::selectedProfilePingMs() const {
    if (auto p = m_profileManager.findById(m_selectedProfileId)) {
        return p->lastPingMs;
    }
    return core::kPingUnknown;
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

QString AppController::activeBackendName() const {
    const QString b = m_connectionManager->telemetry().backendName;
    return b.isEmpty() ? u"idle"_s : b;
}

QString AppController::activeInterfaceName() const {
    const QString n = m_connectionManager->telemetry().interfaceName;
    return n.isEmpty() ? m_settings.interfaceName : n;
}

QString AppController::formatRate(double bytesPerSec) const {
    if (bytesPerSec < 0.5) {
        return m_settings.useBitsPerSecond ? u"0 bps"_s : u"0 B/s"_s;
    }
    if (m_settings.useBitsPerSecond) {
        const double bits = bytesPerSec * 8.0;
        if (bits >= 1e9) return u"%1 Gbps"_s.arg(bits / 1e9, 0, 'f', 2);
        if (bits >= 1e6) return u"%1 Mbps"_s.arg(bits / 1e6, 0, 'f', 2);
        if (bits >= 1e3) return u"%1 Kbps"_s.arg(bits / 1e3, 0, 'f', 1);
        return u"%1 bps"_s.arg(static_cast<qint64>(bits));
    }
    if (bytesPerSec >= 1024.0 * 1024.0 * 1024.0) return u"%1 GiB/s"_s.arg(bytesPerSec / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    if (bytesPerSec >= 1024.0 * 1024.0) return u"%1 MiB/s"_s.arg(bytesPerSec / (1024.0 * 1024.0), 0, 'f', 2);
    if (bytesPerSec >= 1024.0) return u"%1 KiB/s"_s.arg(bytesPerSec / 1024.0, 0, 'f', 1);
    return u"%1 B/s"_s.arg(static_cast<qint64>(bytesPerSec));
}

QString AppController::formatBytes(quint64 bytes) {
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        return u"%1 GiB"_s.arg(static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    }
    if (bytes >= 1024ULL * 1024ULL) {
        return u"%1 MiB"_s.arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 2);
    }
    if (bytes >= 1024ULL) {
        return u"%1 KiB"_s.arg(static_cast<double>(bytes) / 1024.0, 0, 'f', 1);
    }
    return u"%1 B"_s.arg(bytes);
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
    QVariantList out;
    const auto& hist = m_connectionManager->trafficHistory();
    out.reserve(hist.size());
    for (const auto& s : hist) {
        out.append(s.rxBytesPerSec);
    }
    return out;
}

QVariantList AppController::txHistory() const {
    QVariantList out;
    const auto& hist = m_connectionManager->trafficHistory();
    out.reserve(hist.size());
    for (const auto& s : hist) {
        out.append(s.txBytesPerSec);
    }
    return out;
}

double AppController::maxHistoryRate() const {
    double m = 1024.0;
    for (const auto& s : m_connectionManager->trafficHistory()) {
        m = std::max({m, s.rxBytesPerSec, s.txBytesPerSec});
    }
    return m * 1.15;
}

// Settings mutators
void AppController::setInterfaceName(const QString& v) {
    const QString cleaned = v.trimmed().left(15);
    static const QRegularExpression validIf(uR"(^[A-Za-z0-9_-]{1,15}$)"_s);
    if (cleaned.isEmpty() || !validIf.match(cleaned).hasMatch() || cleaned == m_settings.interfaceName) {
        return;
    }
    m_settings.interfaceName = cleaned;
    (void)m_settings.save();
    emit settingsChanged();
}

void AppController::setSimulationMode(bool v) {
    if (m_settings.simulationMode == v) return;
    m_settings.simulationMode = v;
    (void)m_settings.save();
    emit settingsChanged();
}

void AppController::setUseBitsPerSecond(bool v) {
    if (m_settings.useBitsPerSecond == v) return;
    m_settings.useBitsPerSecond = v;
    (void)m_settings.save();
    emit settingsChanged();
    emit telemetryChanged();
}

void AppController::setAutoReconnect(bool v) {
    if (m_settings.autoReconnect == v) return;
    m_settings.autoReconnect = v;
    (void)m_settings.save();
    emit settingsChanged();
}

void AppController::setFailoverEnabled(bool v) {
    if (m_settings.failoverEnabled == v) return;
    m_settings.failoverEnabled = v;
    (void)m_settings.save();
    emit settingsChanged();
}

void AppController::setHandshakeWatchdog(bool v) {
    if (m_settings.handshakeWatchdog == v) return;
    m_settings.handshakeWatchdog = v;
    (void)m_settings.save();
    emit settingsChanged();
}

void AppController::setHandshakeStaleSec(int v) {
    const int clamped = std::clamp(v, 60, 900);
    if (m_settings.handshakeStaleSec == clamped) return;
    m_settings.handshakeStaleSec = clamped;
    (void)m_settings.save();
    emit settingsChanged();
}

void AppController::setMinimizeToTray(bool v) {
    if (m_settings.minimizeToTray == v) return;
    m_settings.minimizeToTray = v;
    (void)m_settings.save();
    emit settingsChanged();
}

void AppController::setLaunchAtLogin(bool v) {
    if (m_settings.launchAtLogin == v) return;
    m_settings.launchAtLogin = v;
    updateAutostartDesktopFile(v);
    (void)m_settings.save();
    emit settingsChanged();
}

void AppController::setConnectOnLaunch(bool v) {
    if (m_settings.connectOnLaunch == v) return;
    m_settings.connectOnLaunch = v;
    (void)m_settings.save();
    emit settingsChanged();
}

void AppController::updateAutostartDesktopFile(bool enabled) {
    const QString autostartDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
        + u"/autostart"_s;
    const QString desktopPath = QDir(autostartDir).filePath(u"lethe.desktop"_s);
    if (!enabled) {
        QFile::remove(desktopPath);
        return;
    }
    QDir().mkpath(autostartDir);
    QSaveFile f(desktopPath);
    if (f.open(QIODevice::WriteOnly)) {
        const QString content =
            u"[Desktop Entry]\nType=Application\nName=Lethe\nComment=AmneziaWG VPN Client\nExec=%1\nX-GNOME-Autostart-enabled=true\n"_s
                .arg(QCoreApplication::applicationFilePath());
        f.write(content.toUtf8());
        (void)f.commit();
    }
}

void AppController::setKillSwitchEnabled(bool v) {
    if (m_settings.killSwitch.enabled == v) return;
    m_settings.killSwitch.enabled = v;
    (void)m_settings.save();
    m_connectionManager->syncKillSwitch();
    emit settingsChanged();
}

void AppController::setKillSwitchStrict(bool v) {
    if (m_settings.killSwitch.strictMode == v) return;
    m_settings.killSwitch.strictMode = v;
    (void)m_settings.save();
    m_connectionManager->syncKillSwitch();
    emit settingsChanged();
}

void AppController::setKillSwitchAllowLan(bool v) {
    if (m_settings.killSwitch.allowLan == v) return;
    m_settings.killSwitch.allowLan = v;
    (void)m_settings.save();
    m_connectionManager->syncKillSwitch();
    emit settingsChanged();
}

void AppController::setKillSwitchBlockIpv6(bool v) {
    if (m_settings.killSwitch.blockIpv6Leaks == v) return;
    m_settings.killSwitch.blockIpv6Leaks = v;
    (void)m_settings.save();
    m_connectionManager->syncKillSwitch();
    emit settingsChanged();
}

void AppController::setKillSwitchBlockDns(bool v) {
    if (m_settings.killSwitch.blockDnsLeaks == v) return;
    m_settings.killSwitch.blockDnsLeaks = v;
    (void)m_settings.save();
    m_connectionManager->syncKillSwitch();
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
    (void)m_settings.save();
    m_connectionManager->syncSplitTunnel();
    emit settingsChanged();
}

void AppController::setSplitBypassLan(bool v) {
    if (m_settings.splitTunnel.bypassLan == v) return;
    m_settings.splitTunnel.bypassLan = v;
    (void)m_settings.save();
    m_connectionManager->syncSplitTunnel();
    emit settingsChanged();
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
    if (!m_settings.simulationMode && !m_daemonPrivileged) {
        startPrivilegedDaemon(m_selectedProfileId);
        return;
    }
    m_connectionManager->connectProfile(m_selectedProfileId);
}

void AppController::connectProfile(const QString& id) {
    selectProfile(id);
    if (!m_settings.simulationMode && !m_daemonPrivileged) {
        startPrivilegedDaemon(id);
        return;
    }
    m_connectionManager->connectProfile(id);
}

void AppController::disconnectTunnel() {
    m_connectionManager->disconnectTunnel();
}

void AppController::toggleConnection() {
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
    selectProfile(profile.id);
    showToast(tr("Imported '%1' (%2)").arg(profile.config.name, protocol::versionToTag(profile.config.detectVersion())));
    return {{u"ok"_s, true}, {u"id"_s, profile.id}, {u"name"_s, profile.config.name}};
}

QVariantMap AppController::importFromFileUrl(const QUrl& fileUrl, const QString& group) {
    const QString localPath = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
    auto res = core::ConfigImporter::importFromFile(localPath);
    if (!res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    const auto profile = m_profileManager.addProfile(res->config, group);
    selectProfile(profile.id);
    showToast(tr("Imported '%1' from file").arg(profile.config.name));
    return {{u"ok"_s, true}, {u"id"_s, profile.id}, {u"name"_s, profile.config.name}};
}

QVariantMap AppController::importFromClipboard() {
    const QClipboard* cb = QGuiApplication::clipboard();
    if (!cb) {
        return {{u"ok"_s, false}, {u"error"_s, tr("Clipboard unavailable")}};
    }
    const QImage img = cb->image();
    if (!img.isNull()) {
        auto res = core::ConfigImporter::importFromQrImage(img);
        if (res) {
            const auto profile = m_profileManager.addProfile(res->config);
            selectProfile(profile.id);
            showToast(tr("Decoded QR from clipboard: '%1'").arg(profile.config.name));
            return {{u"ok"_s, true}, {u"id"_s, profile.id}};
        }
    }
    return importFromText(cb->text());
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
    selectProfile(p.id);
    showToast(tr("Created '%1'").arg(p.config.name));
    return p.id;
}

QString AppController::createSampleLabProfile() {
    const auto p = m_profileManager.createSampleLabProfile();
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
    }
}

QString AppController::duplicateProfile(const QString& id) {
    if (auto copy = m_profileManager.duplicateProfile(id)) {
        selectProfile(copy->id);
        showToast(tr("Duplicated '%1'").arg(copy->config.name));
        return copy->id;
    }
    return {};
}

void AppController::toggleFavorite(const QString& id) {
    m_profileManager.toggleFavorite(id);
}

void AppController::toggleFailover(const QString& id) {
    m_profileManager.toggleFailoverMember(id);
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
        {u"mtu"_s, c.iface.mtu},
        {u"publicKey"_s, c.peer.publicKey},
        {u"presharedKey"_s, c.peer.presharedKey},
        {u"endpointHost"_s, c.peer.endpointHost},
        {u"endpointPort"_s, static_cast<int>(c.peer.endpointPort)},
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

protocol::TunnelConfig AppController::editorMapToConfig(const QVariantMap& m) {
    protocol::TunnelConfig c;
    c.name = m.value(u"name"_s).toString().trimmed();
    c.iface.privateKey = m.value(u"privateKey"_s).toString().trimmed();
    c.iface.addresses = splitListField(m.value(u"addresses"_s).toString());
    c.iface.dnsServers = splitListField(m.value(u"dns"_s).toString());
    c.iface.mtu = m.value(u"mtu"_s).toInt();

    c.peer.publicKey = m.value(u"publicKey"_s).toString().trimmed();
    c.peer.presharedKey = m.value(u"presharedKey"_s).toString().trimmed();
    c.peer.endpointHost = m.value(u"endpointHost"_s).toString().trimmed();
    c.peer.endpointPort = static_cast<uint16_t>(std::clamp(m.value(u"endpointPort"_s).toInt(), 0, 65535));
    c.peer.allowedIps = splitListField(m.value(u"allowedIps"_s).toString());
    c.peer.persistentKeepalive = m.value(u"persistentKeepalive"_s).toString().trimmed();

    auto& o = c.iface.obfuscation;
    o.jc = optUintFromMap(m, u"jc"_s);
    o.jmin = optUintFromMap(m, u"jmin"_s);
    o.jmax = optUintFromMap(m, u"jmax"_s);
    o.s1 = optUintFromMap(m, u"s1"_s);
    o.s2 = optUintFromMap(m, u"s2"_s);
    o.s3 = optUintFromMap(m, u"s3"_s);
    o.s4 = optUintFromMap(m, u"s4"_s);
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
    if (auto p = m_profileManager.findById(id)) {
        return configToEditorMap(*p);
    }
    return {};
}

QVariantMap AppController::saveProfileEditorData(const QString& id, const QVariantMap& data) {
    auto existing = m_profileManager.findById(id);
    if (!existing) {
        return {{u"ok"_s, false}, {u"error"_s, u"Profile not found"_s}};
    }
    existing->config = editorMapToConfig(data);
    if (const QString grp = data.value(u"group"_s).toString().trimmed(); !grp.isEmpty()) {
        existing->group = grp;
    }
    existing->notes = data.value(u"notes"_s).toString();

    const auto report = existing->config.validate();
    if (auto res = m_profileManager.updateProfile(*existing); !res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    emit selectedProfileChanged();
    if (report.valid) {
        showToast(tr("Saved '%1'").arg(existing->config.name));
    } else {
        showToast(tr("Saved with validation warnings/errors"), true);
    }
    return {{u"ok"_s, true}, {u"valid"_s, report.valid}};
}

QVariantMap AppController::validateEditorData(const QVariantMap& data) const {
    const auto cfg = editorMapToConfig(data);
    const auto rep = cfg.validate();
    return QVariantMap{
        {u"valid"_s, rep.valid},
        {u"versionTag"_s, protocol::versionToTag(rep.detectedVersion)},
        {u"versionDisplay"_s, protocol::versionToDisplay(rep.detectedVersion)},
        {u"errors"_s, rep.errorMessages()},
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
    return k ? *k : QString{};
}

QString AppController::exportConfText(const QString& id) const {
    if (auto p = m_profileManager.findById(id)) {
        return protocol::serializeWgConf(p->config);
    }
    return {};
}

QString AppController::exportVpnUri(const QString& id) const {
    if (auto p = m_profileManager.findById(id)) {
        if (auto uri = protocol::encodeVpnUri(p->config)) {
            return *uri;
        }
    }
    return {};
}

QString AppController::exportQrDataUrl(const QString& id, bool asVpnUri) const {
    const QString payload = asVpnUri ? exportVpnUri(id) : exportConfText(id);
    if (payload.isEmpty()) {
        return {};
    }
    auto url = core::QrCodec::encodePngDataUrl(payload, 8, 4);
    return url ? *url : QString{};
}

bool AppController::exportConfToFile(const QString& id, const QUrl& fileUrl) {
    auto p = m_profileManager.findById(id);
    if (!p) return false;
    const QString path = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
    auto res = core::ConfigImporter::exportToConfFile(p->config, path);
    if (!res) {
        showToast(res.error(), true);
        return false;
    }
    showToast(tr("Exported .conf to %1").arg(path));
    return true;
}

bool AppController::exportQrPngToFile(const QString& id, bool asVpnUri, const QUrl& fileUrl) {
    auto p = m_profileManager.findById(id);
    if (!p) return false;
    const QString path = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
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
        showToast(label);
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
        (void)m_settings.save();
        m_connectionManager->syncSplitTunnel();
        emit settingsChanged();
    }
    return true;
}

void AppController::removeSplitCidr(const QString& cidr) {
    if (m_settings.splitTunnel.cidrs.removeAll(cidr) > 0) {
        (void)m_settings.save();
        m_connectionManager->syncSplitTunnel();
        emit settingsChanged();
    }
}

bool AppController::addSplitDomain(const QString& domain) {
    const QString cleaned = domain.trimmed().toLower();
    if (cleaned.isEmpty() || !cleaned.contains(u'.') || cleaned.contains(u' ')) {
        showToast(tr("Enter a valid domain name (e.g. example.com)"), true);
        return false;
    }
    if (!m_settings.splitTunnel.domains.contains(cleaned)) {
        m_settings.splitTunnel.domains.append(cleaned);
        if (m_settings.splitTunnel.mode == ipc::SplitTunnelMode::AllTraffic) {
            m_settings.splitTunnel.mode = ipc::SplitTunnelMode::ExcludeListed;
        }
        (void)m_settings.save();
        m_connectionManager->syncSplitTunnel();
        emit settingsChanged();
    }
    return true;
}

void AppController::removeSplitDomain(const QString& domain) {
    if (m_settings.splitTunnel.domains.removeAll(domain) > 0) {
        (void)m_settings.save();
        m_connectionManager->syncSplitTunnel();
        emit settingsChanged();
    }
}

bool AppController::addExcludedApp(const QString& executablePath) {
    const QString norm = sys::normalizeExecutablePath(executablePath);
    if (norm.isEmpty() || !norm.startsWith(u'/')) {
        showToast(tr("Enter an absolute executable path (e.g. /usr/bin/firefox)"), true);
        return false;
    }
    if (!m_settings.splitTunnel.excludedApps.contains(norm)) {
        m_settings.splitTunnel.excludedApps.append(norm);
        if (m_settings.splitTunnel.mode == ipc::SplitTunnelMode::AllTraffic) {
            m_settings.splitTunnel.mode = ipc::SplitTunnelMode::ExcludeListed;
        }
        (void)m_settings.save();
        m_connectionManager->syncSplitTunnel();
        emit settingsChanged();
        refreshActiveProcesses();
        const QString base = QFileInfo(norm).fileName();
        showToast(m_settings.splitTunnel.mode == ipc::SplitTunnelMode::IncludeOnly
                      ? tr("Added app to VPN list: %1").arg(base)
                      : tr("Excluded application: %1").arg(base));
    }
    return true;
}

bool AppController::addExcludedAppUrl(const QUrl& fileUrl) {
    const QString localPath = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
    return addExcludedApp(localPath);
}

void AppController::removeExcludedApp(const QString& executablePath) {
    if (m_settings.splitTunnel.excludedApps.removeAll(executablePath) > 0) {
        (void)m_settings.save();
        m_connectionManager->syncSplitTunnel();
        emit settingsChanged();
        refreshActiveProcesses();
    }
}

void AppController::toggleExcludedApp(const QString& executablePath) {
    const QString norm = sys::normalizeExecutablePath(executablePath);
    if (m_settings.splitTunnel.excludedApps.contains(norm)) {
        removeExcludedApp(norm);
    } else {
        (void)addExcludedApp(norm);
    }
}

void AppController::refreshActiveProcesses() {
    const auto groups = sys::scanActiveProcesses(true);
    QVariantList list;
    list.reserve(groups.size());
    for (const auto& g : groups) {
        list.append(QVariantMap{
            {u"name"_s, g.displayName},
            {u"path"_s, g.executablePath},
            {u"cgroup"_s, g.cgroupPath},
            {u"count"_s, g.processCount},
            {u"pid"_s, g.samplePid},
            {u"excluded"_s, m_settings.splitTunnel.excludedApps.contains(g.executablePath)},
        });
    }
    m_activeProcesses = list;
    emit activeProcessesChanged();
}

bool AppController::addSplitAppCgroup(const QString& cgroupPath) {
    const QString cleaned = cgroupPath.trimmed();
    if (cleaned.isEmpty() || cleaned.contains(u'"')) {
        showToast(tr("Enter a valid cgroup v2 slice/unit path"), true);
        return false;
    }
    if (!m_settings.splitTunnel.appCgroups.contains(cleaned)) {
        m_settings.splitTunnel.appCgroups.append(cleaned);
        if (m_settings.splitTunnel.mode == ipc::SplitTunnelMode::AllTraffic) {
            m_settings.splitTunnel.mode = ipc::SplitTunnelMode::ExcludeListed;
        }
        (void)m_settings.save();
        m_connectionManager->syncSplitTunnel();
        emit settingsChanged();
    }
    return true;
}

void AppController::removeSplitAppCgroup(const QString& cgroupPath) {
    if (m_settings.splitTunnel.appCgroups.removeAll(cgroupPath) > 0) {
        (void)m_settings.save();
        m_connectionManager->syncSplitTunnel();
        emit settingsChanged();
    }
}

void AppController::addLanBypassCidrs() {
    for (const QString& c : {u"10.0.0.0/8"_s, u"172.16.0.0/12"_s, u"192.168.0.0/16"_s}) {
        if (!m_settings.splitTunnel.cidrs.contains(c)) {
            m_settings.splitTunnel.cidrs.append(c);
        }
    }
    if (m_settings.splitTunnel.mode == ipc::SplitTunnelMode::AllTraffic) {
        m_settings.splitTunnel.mode = ipc::SplitTunnelMode::ExcludeListed;
    }
    (void)m_settings.save();
    m_connectionManager->syncSplitTunnel();
    emit settingsChanged();
    showToast(tr("Added RFC1918 private LAN ranges"));
}

QString AppController::previewNftablesScript() const {
    daemon::FirewallContext ctx;
    ctx.tunnelInterface = m_settings.interfaceName;
    if (auto p = m_profileManager.findById(m_selectedProfileId)) {
        ctx.endpointIp = p->config.peer.endpointHost;
        ctx.endpointPort = p->config.peer.endpointPort;
        ctx.dnsServers = p->config.iface.dnsServers;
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
    ctx.tunnelConnected = true;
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
        m_profileModel->sortByLatency();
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

QVariantMap AppController::unlockVault(const QString& passphrase) {
    auto res = m_profileManager.unlock(passphrase);
    if (!res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    ensureSelectedProfileValid();
    showToast(tr("Vault unlocked"));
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
    const QString path = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
    auto res = m_profileManager.exportEncryptedBackup(path, passphrase);
    if (!res) {
        showToast(res.error(), true);
        return {{u"ok"_s, false}, {u"error"_s, res.error()}};
    }
    showToast(tr("Encrypted backup saved"));
    return {{u"ok"_s, true}};
}

QVariantMap AppController::importVaultBackup(const QUrl& fileUrl, const QString& passphrase) {
    const QString path = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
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
    const QString path = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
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
