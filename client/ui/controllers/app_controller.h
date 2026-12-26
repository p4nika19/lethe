#pragma once

#include "client/core/managers/connection_manager.h"
#include "client/core/managers/daemon_client.h"
#include "client/core/managers/diagnostics_manager.h"
#include "client/core/managers/profile_manager.h"
#include "client/core/models/app_settings.h"
#include "client/ui/models/log_list_model.h"
#include "client/ui/models/profile_list_model.h"
#include "daemon/core/tunnel_daemon.h"
#include "daemon/ipc/daemon_ipc_server.h"

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QTranslator>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

class QQmlEngine;

namespace lethe {
namespace ui {

class AppController final : public QObject {
    Q_OBJECT

    // Models
    Q_PROPERTY(ProfileListModel* profileModel READ profileModel CONSTANT)
    Q_PROPERTY(ProfileListModel* allProfilesModel READ allProfilesModel CONSTANT)
    Q_PROPERTY(LogListModel* logModel READ logModel CONSTANT)

    // Theme & UI state
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(QString uiFontFamily READ uiFontFamily CONSTANT)
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY appearanceChanged)
    Q_PROPERTY(bool darkMode READ darkMode NOTIFY appearanceChanged)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(int languageIndex READ languageIndex NOTIFY languageChanged)
    Q_PROPERTY(QString daemonModeLabel READ daemonModeLabel NOTIFY daemonStateChanged)
    Q_PROPERTY(bool daemonConnected READ daemonConnected NOTIFY daemonStateChanged)
    Q_PROPERTY(bool daemonPrivileged READ daemonPrivileged NOTIFY daemonStateChanged)
    Q_PROPERTY(bool elevatingDaemon READ elevatingDaemon NOTIFY daemonStateChanged)
    Q_PROPERTY(bool trayAvailable READ trayAvailable NOTIFY daemonStateChanged)
    Q_PROPERTY(QString toastMessage READ toastMessage NOTIFY toastChanged)
    Q_PROPERTY(bool toastIsError READ toastIsError NOTIFY toastChanged)

    // Selected profile metadata (split ID switch vs metadata/ping updates so editors don't lose drafts)
    Q_PROPERTY(QString selectedProfileId READ selectedProfileId WRITE selectProfile NOTIFY selectedProfileIdChanged)
    Q_PROPERTY(QString selectedProfileName READ selectedProfileName NOTIFY selectedProfileMetaChanged)
    Q_PROPERTY(QString selectedProfileEndpoint READ selectedProfileEndpoint NOTIFY selectedProfileMetaChanged)
    Q_PROPERTY(QString selectedProfileVersion READ selectedProfileVersion NOTIFY selectedProfileMetaChanged)
    Q_PROPERTY(QString selectedProfileIp READ selectedProfileIp NOTIFY selectedProfileMetaChanged)
    Q_PROPERTY(QString selectedProfileObfSummary READ selectedProfileObfSummary NOTIFY selectedProfileMetaChanged)
    Q_PROPERTY(QString selectedProfileDns READ selectedProfileDns NOTIFY selectedProfileMetaChanged)
    Q_PROPERTY(int selectedProfileMtu READ selectedProfileMtu NOTIFY selectedProfileMetaChanged)
    Q_PROPERTY(int selectedProfilePingMs READ selectedProfilePingMs NOTIFY selectedProfileMetaChanged)
    Q_PROPERTY(bool selectedProfileFavorite READ selectedProfileFavorite NOTIFY selectedProfileMetaChanged)
    Q_PROPERTY(bool selectedProfileFailover READ selectedProfileFailover NOTIFY selectedProfileMetaChanged)

    // Connection state (low-frequency transitions)
    Q_PROPERTY(int connectionState READ connectionState NOTIFY connectionStateChanged)
    Q_PROPERTY(QString connectionStateText READ connectionStateText NOTIFY connectionStateChanged)
    Q_PROPERTY(bool isConnected READ isConnected NOTIFY connectionStateChanged)
    Q_PROPERTY(bool isBusy READ isBusy NOTIFY connectionStateChanged)
    Q_PROPERTY(QString activeProfileId READ activeProfileId NOTIFY connectionStateChanged)
    Q_PROPERTY(QString activeProfileName READ activeProfileName NOTIFY connectionStateChanged)
    Q_PROPERTY(QString activeProfileVersion READ activeProfileVersion NOTIFY connectionStateChanged)
    Q_PROPERTY(QString activeProfileEndpoint READ activeProfileEndpoint NOTIFY connectionStateChanged)
    Q_PROPERTY(QString activeProfileIp READ activeProfileIp NOTIFY connectionStateChanged)
    Q_PROPERTY(QString activeProfileDns READ activeProfileDns NOTIFY connectionStateChanged)
    Q_PROPERTY(QString activeProfileObfSummary READ activeProfileObfSummary NOTIFY connectionStateChanged)
    Q_PROPERTY(int activeProfileMtu READ activeProfileMtu NOTIFY connectionStateChanged)
    Q_PROPERTY(QString activeBackendName READ activeBackendName NOTIFY connectionStateChanged)
    Q_PROPERTY(QString activeInterfaceName READ activeInterfaceName NOTIFY connectionStateChanged)
    Q_PROPERTY(bool killSwitchArmed READ killSwitchArmed NOTIFY connectionStateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY connectionStateChanged)

    // Live 1 Hz telemetry counters
    Q_PROPERTY(QString rxRateText READ rxRateText NOTIFY telemetryChanged)
    Q_PROPERTY(QString txRateText READ txRateText NOTIFY telemetryChanged)
    Q_PROPERTY(QString rxTotalText READ rxTotalText NOTIFY telemetryChanged)
    Q_PROPERTY(QString txTotalText READ txTotalText NOTIFY telemetryChanged)
    Q_PROPERTY(QString peakRxText READ peakRxText NOTIFY telemetryChanged)
    Q_PROPERTY(QString peakTxText READ peakTxText NOTIFY telemetryChanged)
    Q_PROPERTY(QString uptimeText READ uptimeText NOTIFY telemetryChanged)
    Q_PROPERTY(QString handshakeAgeText READ handshakeAgeText NOTIFY telemetryChanged)

    // Traffic graph series
    Q_PROPERTY(QVariantList rxHistory READ rxHistory NOTIFY trafficHistoryChanged)
    Q_PROPERTY(QVariantList txHistory READ txHistory NOTIFY trafficHistoryChanged)
    Q_PROPERTY(double maxHistoryRate READ maxHistoryRate NOTIFY trafficHistoryChanged)
    Q_PROPERTY(QString maxHistoryRateText READ maxHistoryRateText NOTIFY trafficHistoryChanged)

    // Settings
    Q_PROPERTY(QString interfaceName READ interfaceName WRITE setInterfaceName NOTIFY settingsChanged)
    Q_PROPERTY(bool simulationMode READ simulationMode WRITE setSimulationMode NOTIFY settingsChanged)
    Q_PROPERTY(bool useBitsPerSecond READ useBitsPerSecond WRITE setUseBitsPerSecond NOTIFY appearanceChanged)
    Q_PROPERTY(bool autoReconnect READ autoReconnect WRITE setAutoReconnect NOTIFY settingsChanged)
    Q_PROPERTY(bool failoverEnabled READ failoverEnabled WRITE setFailoverEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool handshakeWatchdog READ handshakeWatchdog WRITE setHandshakeWatchdog NOTIFY settingsChanged)
    Q_PROPERTY(int handshakeStaleSec READ handshakeStaleSec WRITE setHandshakeStaleSec NOTIFY settingsChanged)
    Q_PROPERTY(bool minimizeToTray READ minimizeToTray WRITE setMinimizeToTray NOTIFY settingsChanged)
    Q_PROPERTY(bool launchAtLogin READ launchAtLogin WRITE setLaunchAtLogin NOTIFY settingsChanged)
    Q_PROPERTY(bool connectOnLaunch READ connectOnLaunch WRITE setConnectOnLaunch NOTIFY settingsChanged)

    // Kill Switch & Split Tunnel
    Q_PROPERTY(bool killSwitchEnabled READ killSwitchEnabled WRITE setKillSwitchEnabled NOTIFY splitFirewallChanged)
    Q_PROPERTY(bool killSwitchStrict READ killSwitchStrict WRITE setKillSwitchStrict NOTIFY splitFirewallChanged)
    Q_PROPERTY(bool killSwitchAllowLan READ killSwitchAllowLan WRITE setKillSwitchAllowLan NOTIFY splitFirewallChanged)
    Q_PROPERTY(bool killSwitchBlockIpv6 READ killSwitchBlockIpv6 WRITE setKillSwitchBlockIpv6 NOTIFY splitFirewallChanged)
    Q_PROPERTY(bool killSwitchBlockDns READ killSwitchBlockDns WRITE setKillSwitchBlockDns NOTIFY splitFirewallChanged)

    Q_PROPERTY(int splitMode READ splitMode WRITE setSplitMode NOTIFY splitFirewallChanged)
    Q_PROPERTY(QStringList splitCidrs READ splitCidrs NOTIFY splitFirewallChanged)
    Q_PROPERTY(QStringList splitDomains READ splitDomains NOTIFY splitFirewallChanged)
    Q_PROPERTY(QStringList splitExcludedApps READ splitExcludedApps NOTIFY splitFirewallChanged)
    Q_PROPERTY(QStringList splitAppCgroups READ splitAppCgroups NOTIFY splitFirewallChanged)
    Q_PROPERTY(bool splitBypassLan READ splitBypassLan WRITE setSplitBypassLan NOTIFY splitFirewallChanged)
    Q_PROPERTY(QVariantList activeProcesses READ activeProcesses NOTIFY activeProcessesChanged)

    // Vault security
    Q_PROPERTY(bool vaultLocked READ vaultLocked NOTIFY vaultStateChanged)
    Q_PROPERTY(bool vaultPassphraseProtected READ vaultPassphraseProtected NOTIFY vaultStateChanged)
    Q_PROPERTY(QString vaultLoadError READ vaultLoadError NOTIFY vaultStateChanged)

    // Diagnostics
    Q_PROPERTY(QVariantList doctorChecks READ doctorChecks NOTIFY diagnosticsChanged)
    Q_PROPERTY(bool benchmarkRunning READ benchmarkRunning NOTIFY diagnosticsChanged)
    Q_PROPERTY(int benchmarkCompleted READ benchmarkCompleted NOTIFY diagnosticsChanged)
    Q_PROPERTY(int benchmarkTotal READ benchmarkTotal NOTIFY diagnosticsChanged)
    Q_PROPERTY(bool probeRunning READ probeRunning NOTIFY diagnosticsChanged)
    Q_PROPERTY(QString publicIp READ publicIp NOTIFY diagnosticsChanged)
    Q_PROPERTY(QString dnsProbeText READ dnsProbeText NOTIFY diagnosticsChanged)
    Q_PROPERTY(QVariantList obfuscationPresets READ obfuscationPresets NOTIFY languageChanged)

public:
    explicit AppController(QObject* parent = nullptr);
    ~AppController() override;

    void initialize(bool headless = false);
    void attachQmlEngine(QQmlEngine* engine);

    ProfileListModel* profileModel() { return m_profileModel.get(); }
    ProfileListModel* allProfilesModel() { return m_allProfilesModel.get(); }
    LogListModel* logModel() { return m_logModel.get(); }
    core::ProfileManager* profileManager() { return &m_profileManager; }
    core::ConnectionManager* connectionManager() { return m_connectionManager.get(); }

    QString appVersion() const;
    QString uiFontFamily() const;
    QString theme() const { return m_settings.theme; }
    void setTheme(const QString& theme);
    bool darkMode() const { return m_settings.theme != QStringLiteral("light"); }
    Q_INVOKABLE void toggleTheme();

    QString language() const { return m_settings.language; }
    int languageIndex() const;
    Q_INVOKABLE void setLanguage(const QString& lang);
    Q_INVOKABLE void setLanguageByIndex(int index);

    QString daemonModeLabel() const;
    bool daemonConnected() const { return m_daemonClient.isConnected(); }
    bool daemonPrivileged() const { return m_daemonPrivileged; }
    bool elevatingDaemon() const { return m_elevatingDaemon; }
    bool trayAvailable() const { return m_trayAvailable; }
    void setTrayAvailable(bool available);
    QString toastMessage() const { return m_toastMessage; }
    bool toastIsError() const { return m_toastIsError; }
    Q_INVOKABLE void dismissToast();

    QString selectedProfileId() const { return m_selectedProfileId; }
    Q_INVOKABLE void selectProfile(const QString& id);
    QString selectedProfileName() const;
    QString selectedProfileEndpoint() const;
    QString selectedProfileVersion() const;
    QString selectedProfileIp() const;
    QString selectedProfileObfSummary() const;
    QString selectedProfileDns() const;
    int selectedProfileMtu() const;
    int selectedProfilePingMs() const;
    bool selectedProfileFavorite() const;
    bool selectedProfileFailover() const;

    int connectionState() const;
    QString connectionStateText() const;
    bool isConnected() const;
    bool isBusy() const;
    QString activeProfileId() const;
    QString activeProfileName() const;
    QString activeProfileVersion() const;
    QString activeProfileEndpoint() const;
    QString activeProfileIp() const;
    QString activeProfileDns() const;
    QString activeProfileObfSummary() const;
    int activeProfileMtu() const;
    QString activeBackendName() const;
    QString activeInterfaceName() const;
    QString rxRateText() const;
    QString txRateText() const;
    QString rxTotalText() const;
    QString txTotalText() const;
    QString peakRxText() const;
    QString peakTxText() const;
    QString uptimeText() const;
    QString handshakeAgeText() const;
    bool killSwitchArmed() const;
    QString lastError() const;

    QVariantList rxHistory() const;
    QVariantList txHistory() const;
    double maxHistoryRate() const;
    QString maxHistoryRateText() const;

    // Settings accessors
    QString interfaceName() const { return m_settings.interfaceName; }
    void setInterfaceName(const QString& v);
    bool simulationMode() const { return m_settings.simulationMode; }
    void setSimulationMode(bool v);
    bool useBitsPerSecond() const { return m_settings.useBitsPerSecond; }
    void setUseBitsPerSecond(bool v);
    bool autoReconnect() const { return m_settings.autoReconnect; }
    void setAutoReconnect(bool v);
    bool failoverEnabled() const { return m_settings.failoverEnabled; }
    void setFailoverEnabled(bool v);
    bool handshakeWatchdog() const { return m_settings.handshakeWatchdog; }
    void setHandshakeWatchdog(bool v);
    int handshakeStaleSec() const { return m_settings.handshakeStaleSec; }
    void setHandshakeStaleSec(int v);
    bool minimizeToTray() const { return m_settings.minimizeToTray; }
    void setMinimizeToTray(bool v);
    bool launchAtLogin() const { return m_settings.launchAtLogin; }
    void setLaunchAtLogin(bool v);
    bool connectOnLaunch() const { return m_settings.connectOnLaunch; }
    void setConnectOnLaunch(bool v);

    // Kill Switch & Split Tunnel
    bool killSwitchEnabled() const { return m_settings.killSwitch.enabled; }
    void setKillSwitchEnabled(bool v);
    bool killSwitchStrict() const { return m_settings.killSwitch.strictMode; }
    void setKillSwitchStrict(bool v);
    bool killSwitchAllowLan() const { return m_settings.killSwitch.allowLan; }
    void setKillSwitchAllowLan(bool v);
    bool killSwitchBlockIpv6() const { return m_settings.killSwitch.blockIpv6Leaks; }
    void setKillSwitchBlockIpv6(bool v);
    bool killSwitchBlockDns() const { return m_settings.killSwitch.blockDnsLeaks; }
    void setKillSwitchBlockDns(bool v);

    int splitMode() const { return static_cast<int>(m_settings.splitTunnel.mode); }
    void setSplitMode(int mode);
    QStringList splitCidrs() const { return m_settings.splitTunnel.cidrs; }
    QStringList splitDomains() const { return m_settings.splitTunnel.domains; }
    QStringList splitExcludedApps() const { return m_settings.splitTunnel.excludedApps; }
    QStringList splitAppCgroups() const { return m_settings.splitTunnel.appCgroups; }
    bool splitBypassLan() const { return m_settings.splitTunnel.bypassLan; }
    void setSplitBypassLan(bool v);
    QVariantList activeProcesses() const { return m_activeProcesses; }

    bool vaultLocked() const { return m_profileManager.isLocked(); }
    bool vaultPassphraseProtected() const { return m_profileManager.isPassphraseProtected(); }
    QString vaultLoadError() const { return m_profileManager.loadError(); }

    QVariantList doctorChecks() const { return m_doctorChecks; }
    bool benchmarkRunning() const { return m_benchmarkRunning; }
    int benchmarkCompleted() const { return m_benchmarkCompleted; }
    int benchmarkTotal() const { return m_benchmarkTotal; }
    bool probeRunning() const { return m_probeRunning; }
    QString publicIp() const;
    QString dnsProbeText() const;
    QVariantList obfuscationPresets() const;

    // Actions callable from QML
    Q_INVOKABLE void startPrivilegedDaemon(const QString& connectProfileIdAfter = {});
    Q_INVOKABLE void connectSelected();
    Q_INVOKABLE void connectProfile(const QString& id);
    Q_INVOKABLE void disconnectTunnel();
    Q_INVOKABLE void toggleConnection();

    Q_INVOKABLE QVariantMap importFromText(const QString& rawText, const QString& group = QStringLiteral("Default"));
    Q_INVOKABLE QVariantMap importFromFileUrl(const QUrl& fileUrl, const QString& group = QStringLiteral("Default"));
    Q_INVOKABLE QVariantMap importFromClipboard(const QString& group = QStringLiteral("Default"));
    Q_INVOKABLE QString createBlankProfile(const QString& name);
    Q_INVOKABLE QString createSampleLabProfile();
    Q_INVOKABLE void deleteProfile(const QString& id);
    Q_INVOKABLE QString duplicateProfile(const QString& id);
    Q_INVOKABLE void toggleFavorite(const QString& id);
    Q_INVOKABLE void toggleFailover(const QString& id);

    Q_INVOKABLE QVariantMap getProfileEditorData(const QString& id) const;
    Q_INVOKABLE QVariantMap saveProfileEditorData(const QString& id, const QVariantMap& data);
    Q_INVOKABLE QVariantMap validateEditorData(const QVariantMap& data) const;
    Q_INVOKABLE QVariantMap applyPresetToEditor(const QString& presetId, const QVariantMap& current) const;
    Q_INVOKABLE QVariantMap randomizeEditorObfuscation(int targetVersion, const QVariantMap& current) const;
    Q_INVOKABLE QVariantMap inspectCps(const QString& expression) const;

    Q_INVOKABLE QVariantMap generateKeyPair() const;
    Q_INVOKABLE QVariantMap derivePublicKey(const QString& privateKey) const;
    Q_INVOKABLE QString generateRandomKey32() const;

    Q_INVOKABLE QString exportConfText(const QString& id) const;
    Q_INVOKABLE QString exportVpnUri(const QString& id) const;
    Q_INVOKABLE QString exportQrDataUrl(const QString& id, bool asVpnUri) const;
    Q_INVOKABLE QVariantMap exportQrPayload(const QString& id, bool asVpnUri) const;
    Q_INVOKABLE bool exportConfToFile(const QString& id, const QUrl& fileUrl);
    Q_INVOKABLE bool exportQrPngToFile(const QString& id, bool asVpnUri, const QUrl& fileUrl);
    Q_INVOKABLE void copyToClipboard(const QString& text, const QString& label = {});
    Q_INVOKABLE void copySecretToClipboard(const QString& text, const QString& label = {});

    Q_INVOKABLE bool addSplitCidr(const QString& cidr);
    Q_INVOKABLE void removeSplitCidr(const QString& cidr);
    Q_INVOKABLE bool addSplitDomain(const QString& domain);
    Q_INVOKABLE void removeSplitDomain(const QString& domain);
    Q_INVOKABLE bool addExcludedApp(const QString& executablePath);
    Q_INVOKABLE bool addExcludedAppUrl(const QUrl& fileUrl);
    Q_INVOKABLE void removeExcludedApp(const QString& executablePath);
    Q_INVOKABLE void toggleExcludedApp(const QString& executablePath);
    Q_INVOKABLE void refreshActiveProcesses();
    Q_INVOKABLE void refreshActiveProcessesAsync();
    Q_INVOKABLE bool addSplitAppCgroup(const QString& cgroupPath);
    Q_INVOKABLE void removeSplitAppCgroup(const QString& cgroupPath);
    Q_INVOKABLE void addLanBypassCidrs();
    Q_INVOKABLE QString previewNftablesScript() const;

    Q_INVOKABLE void runDoctor();
    Q_INVOKABLE void benchmarkProfiles();
    Q_INVOKABLE void sortOrPingFastest();
    Q_INVOKABLE void checkPublicIp();
    Q_INVOKABLE void probeSingleProfile(const QString& id);

    Q_INVOKABLE QVariantMap unlockVault(const QString& passphrase, bool showToastOnError = true);
    Q_INVOKABLE void lockVault();
    Q_INVOKABLE QVariantMap backupAndResetCorruptedVault();
    Q_INVOKABLE QVariantMap setVaultPassphrase(const QString& passphrase);
    Q_INVOKABLE QVariantMap clearVaultPassphrase();
    Q_INVOKABLE QVariantMap exportVaultBackup(const QUrl& fileUrl, const QString& passphrase);
    Q_INVOKABLE QVariantMap importVaultBackup(const QUrl& fileUrl, const QString& passphrase);

    Q_INVOKABLE void copyLogsToClipboard();
    Q_INVOKABLE bool exportLogsToFile(const QUrl& fileUrl);
    Q_INVOKABLE void clearLogs();
    Q_INVOKABLE void showToast(const QString& msg, bool isError = false);

signals:
    void settingsChanged();
    void appearanceChanged();
    void splitFirewallChanged();
    void languageChanged();
    void daemonStateChanged();
    void toastChanged();
    void selectedProfileChanged();
    void selectedProfileIdChanged();
    void selectedProfileMetaChanged();
    void connectionStateChanged();
    void telemetryChanged();
    void trafficHistoryChanged();
    void vaultStateChanged();
    void diagnosticsChanged();
    void activeProcessesChanged();

private:
    static protocol::TunnelConfig editorMapToConfig(
        const QVariantMap& map,
        const protocol::TunnelConfig* base = nullptr,
        QStringList* parseErrors = nullptr);
    static QVariantMap configToEditorMap(const core::TunnelProfile& profile);
    static QString locateLethedBinary();
    static QString fileUrlToLocalPath(const QUrl& url);
    QString formatRate(double bytesPerSec) const;
    QString formatBytes(quint64 bytes) const;
    QString obfSummaryForProfile(const core::TunnelProfile* p) const;
    void saveSettingsAndWarn();
    void commitSplitTunnelChange();
    void updateActiveProcessFlagsInPlace();
    void detachPkexecProcess(bool terminateFirst);
    void ensureSelectedProfileValid();
    void setupDaemonConnection(bool headless);
    void attemptDaemonReconnect();
    void refreshDaemonPrivileges(bool connectAfterIfRequested = false);
    void updateAutostartDesktopFile(bool enabled);
    void applyLanguage(const QString& langCode);
    void rebuildDoctorChecks(const ipc::DoctorReport& report);
    void rebuildTrafficHistoryCache();

    core::AppSettings m_settings;
    QQmlEngine* m_qmlEngine = nullptr;
    QTranslator m_translator;
    bool m_translatorInstalled = false;
    bool m_headless = false;
    bool m_pendingAutoConnectOnLaunch = false;
    ipc::DoctorReport m_lastDoctorReport;
    enum class DaemonMode { Offline, System, User, Embedded, EmbeddedHeadless };
    DaemonMode m_daemonMode = DaemonMode::Offline;
    bool m_daemonPrivileged = false;
    bool m_elevatingDaemon = false;
    bool m_switchingDaemonSocket = false;
    bool m_trayAvailable = false;
    QString m_pendingConnectProfileId;
    QTimer m_elevationPollTimer;
    QTimer m_daemonReconnectTimer;
    int m_elevationPollAttempts = 0;
    int m_daemonReconnectAttempts = 0;
    std::unique_ptr<QProcess> m_pkexecProcess;
    QVariantList m_activeProcesses;
    bool m_processScanInFlight = false;
    core::ProfileManager m_profileManager;
    core::DaemonClient m_daemonClient;
    std::unique_ptr<core::ConnectionManager> m_connectionManager;
    std::unique_ptr<core::DiagnosticsManager> m_diagnosticsManager;

    std::unique_ptr<daemon::TunnelDaemon> m_embeddedDaemon;
    std::unique_ptr<daemon::DaemonIpcServer> m_embeddedServer;

    std::unique_ptr<ProfileListModel> m_profileModel;
    std::unique_ptr<ProfileListModel> m_allProfilesModel;
    std::unique_ptr<LogListModel> m_logModel;

    QString m_selectedProfileId;
    QString m_toastMessage;
    bool m_toastIsError = false;
    QTimer m_toastTimer;
    QTimer m_clockTimer;
    QTimer m_clipboardClearTimer;
    QString m_lastSecretClipboardText;

    QVariantList m_cachedRxHistory;
    QVariantList m_cachedTxHistory;
    double m_cachedMaxHistoryRate = 1024.0;

    QVariantList m_doctorChecks;
    bool m_benchmarkRunning = false;
    bool m_sortAfterBenchmark = false;
    int m_benchmarkCompleted = 0;
    int m_benchmarkTotal = 0;
    bool m_probeRunning = false;
};

} // namespace ui
} // namespace lethe
