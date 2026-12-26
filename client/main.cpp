#include "client/app/tray_controller.h"
#include "client/ui/controllers/app_controller.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFont>
#include <QFontDatabase>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QWindow>

#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

QString singleInstanceServerName() {
    return u"lethe-gui-instance-%1"_s.arg(static_cast<qulonglong>(::getuid()));
}

bool notifyExistingInstance(const QString& serverName) {
    QLocalSocket probe;
    probe.connectToServer(serverName, QIODevice::WriteOnly);
    if (!probe.waitForConnected(200)) {
        return false;
    }
    probe.write("raise\n");
    probe.flush();
    (void)probe.waitForBytesWritten(200);
    probe.disconnectFromServer();
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(u"Lethe"_s);
    app.setOrganizationName(u"Lethe"_s);
    app.setApplicationVersion(QString::fromLatin1(LETHE_VERSION_STR));
    app.setDesktopFileName(u"lethe"_s);
    app.setWindowIcon(QIcon(u":/icons/lethe.svg"_s));

    QQuickStyle::setStyle(u"Basic"_s);

    const QStringList families = QFontDatabase::families();
    if (families.contains(u"Adwaita Sans"_s)) {
        app.setFont(QFont(u"Adwaita Sans"_s, 10));
    } else if (families.contains(u"Noto Sans"_s)) {
        app.setFont(QFont(u"Noto Sans"_s, 10));
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(u"Lethe — Modern AmneziaWG VPN Client"_s);
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption minimizedOpt({u"m"_s, u"minimized"_s}, u"Start minimized to system tray"_s);
    parser.addOption(minimizedOpt);
    parser.process(app);

    // Single-instance guard: raise existing window if Lethe GUI is already running for this user
    const QString instanceName = singleInstanceServerName();
    if (notifyExistingInstance(instanceName)) {
        return 0;
    }
    QLocalServer instanceServer;
    QLocalServer::removeServer(instanceName);
    instanceServer.setSocketOptions(QLocalServer::UserAccessOption);
    (void)instanceServer.listen(instanceName);

    lethe::ui::AppController controller;
    controller.initialize(false);

    const bool startMinimized = parser.isSet(minimizedOpt) && controller.minimizeToTray();

    QQmlApplicationEngine engine;
    controller.attachQmlEngine(&engine);
    engine.addImportPath(u"qrc:/qml"_s);
    engine.rootContext()->setContextProperty(u"App"_s, &controller);
    engine.rootContext()->setContextProperty(u"StartMinimized"_s, startMinimized);

    const QUrl mainUrl(u"qrc:/qml/Main.qml"_s);
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        [] { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);
    engine.load(mainUrl);

    if (engine.rootObjects().isEmpty()) {
        return 1;
    }

    auto* window = qobject_cast<QWindow*>(engine.rootObjects().first());
    lethe::app::TrayController tray(&controller, window);

    // If --minimized was requested but no system tray exists, show window so the app isn't stranded hidden
    if (window && startMinimized && !tray.isAvailable()) {
        window->show();
    }

    QObject::connect(&instanceServer, &QLocalServer::newConnection, &tray, [&instanceServer, &tray] {
        while (QLocalSocket* sock = instanceServer.nextPendingConnection()) {
            sock->deleteLater();
        }
        tray.showAndRaiseWindow();
    });

    auto syncQuitPolicy = [&app, &controller, &tray, window, startMinimized] {
        const bool canKeepInTray = controller.minimizeToTray() && tray.isAvailable();
        app.setQuitOnLastWindowClosed(!canKeepInTray);
        if (window && startMinimized && !window->isVisible() && !tray.isAvailable()) {
            window->show();
        }
    };
    syncQuitPolicy();
    // Bind context to &tray (NOT &app) so signals auto-disconnect before stack-local tray is destroyed
    QObject::connect(&controller, &lethe::ui::AppController::settingsChanged, &tray, syncQuitPolicy);
    QObject::connect(&tray, &lethe::app::TrayController::availabilityChanged, &tray, syncQuitPolicy);

    return app.exec();
}
