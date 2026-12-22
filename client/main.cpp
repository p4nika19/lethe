#include "client/app/tray_controller.h"
#include "client/ui/controllers/app_controller.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFont>
#include <QFontDatabase>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QWindow>

using namespace Qt::StringLiterals;

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(u"Lethe"_s);
    app.setOrganizationName(u"Lethe"_s);
    app.setApplicationVersion(QString::fromLatin1(LETHE_VERSION_STR));
    app.setDesktopFileName(u"lethe"_s);
    app.setWindowIcon(lethe::app::TrayController::renderStatusIcon(0));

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

    lethe::ui::AppController controller;
    controller.initialize(false);

    QQmlApplicationEngine engine;
    controller.attachQmlEngine(&engine);
    engine.addImportPath(u"qrc:/qml"_s);
    engine.rootContext()->setContextProperty(u"App"_s, &controller);

    const QUrl mainUrl(u"qrc:/qml/Main.qml"_s);
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);
    engine.load(mainUrl);

    if (engine.rootObjects().isEmpty()) {
        return 1;
    }

    auto* window = qobject_cast<QWindow*>(engine.rootObjects().first());
    if (window) {
        if (parser.isSet(minimizedOpt) && controller.minimizeToTray()) {
            window->hide();
        }
    }

    lethe::app::TrayController tray(&controller, window);
    auto syncQuitPolicy = [&]() {
        app.setQuitOnLastWindowClosed(!controller.minimizeToTray() || !tray.isAvailable());
    };
    syncQuitPolicy();
    QObject::connect(&controller, &lethe::ui::AppController::settingsChanged, &app, syncQuitPolicy);
    QObject::connect(&tray, &lethe::app::TrayController::availabilityChanged, &app, syncQuitPolicy);

    return app.exec();
}
