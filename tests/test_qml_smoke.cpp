#include "tests/test_qml_smoke.h"

#include "client/ui/controllers/app_controller.h"
#include "client/ui/models/log_list_model.h"
#include "client/ui/models/profile_list_model.h"
#include "common/logging/logger.h"

#include <QDir>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

void LetheQmlSmokeTest::initTestCase() {
    QQuickStyle::setStyle(u"Basic"_s);
}

void LetheQmlSmokeTest::loadsMainAndAllPagesWithZeroWarnings() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    qputenv("XDG_CONFIG_HOME", tmp.path().toUtf8());
    qputenv("XDG_DATA_HOME", tmp.path().toUtf8());

    lethe::ui::AppController controller;
    controller.initialize(true);
    controller.setSimulationMode(true);
    controller.setKillSwitchEnabled(true);
    (void)controller.addSplitCidr(u"192.168.0.0/16"_s);
    (void)controller.addSplitDomain(u"internal.corp.local"_s);
    (void)controller.addExcludedApp(u"/usr/lib/firefox/firefox"_s);
    (void)controller.addSplitAppCgroup(u"user.slice/user-1000.slice/app-firefox.slice"_s);
    controller.refreshActiveProcesses();
    QVERIFY(!controller.activeProcesses().isEmpty());
    const QString p1 = controller.createSampleLabProfile();
    const QString p2 = controller.createBlankProfile(u"Tokyo · AWG 2.0 Edge"_s);
    QVERIFY(!p1.isEmpty());
    QVERIFY(!p2.isEmpty());
    controller.selectProfile(p1);
    controller.connectSelected();

    QTRY_VERIFY_WITH_TIMEOUT(controller.isConnected(), 3000);
    QTest::qWait(2200);

    QList<QQmlError> qmlWarnings;
    QQmlApplicationEngine engine;
    controller.attachQmlEngine(&engine);
    engine.addImportPath(u"qrc:/qml"_s);
    engine.rootContext()->setContextProperty(u"App"_s, &controller);
    connect(&engine, &QQmlApplicationEngine::warnings, this,
            [&](const QList<QQmlError>& warnings) { qmlWarnings.append(warnings); });

    // Start in English, then verify live Russian retranslation across all pages
    controller.setLanguage(u"en"_s);
    QCOMPARE(controller.connectionStateText(), u"Connected"_s);

    engine.load(QUrl(u"qrc:/qml/Main.qml"_s));
    QCOMPARE(engine.rootObjects().size(), 1);

    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    QVERIFY(window != nullptr);

    const QString shotDir = qEnvironmentVariable("LETHE_SCREENSHOT_DIR");
    auto captureIfRequested = [&](const QString& fileName) {
        if (shotDir.isEmpty()) return;
        QDir().mkpath(shotDir);
        QTest::qWait(220);
        const QImage img = window->grabWindow();
        if (!img.isNull()) {
            img.save(QDir(shotDir).filePath(fileName));
        }
    };

    // Switch live to Russian and verify C++ + QML retranslation
    controller.setLanguage(u"ru"_s);
    QCOMPARE(controller.connectionStateText(), u"Подключено"_s);
    QCOMPARE(controller.languageIndex(), 1);
    const auto presetsRu = controller.obfuscationPresets();
    QVERIFY(!presetsRu.isEmpty());
    QCOMPARE(presetsRu.first().toMap().value(u"name"_s).toString(),
             u"AWG 3.1 Сбалансированная скрытность"_s);

    for (int page = 0; page <= 6; ++page) {
        window->setProperty("currentPage", page);
        QTest::qWait(100);
        if (page == 0) captureIfRequested(u"ru_01_overview_dark.png"_s);
        if (page == 1) captureIfRequested(u"ru_02_tunnels_dark.png"_s);
        if (page == 2) captureIfRequested(u"ru_03_obfuscation_dark.png"_s);
        if (page == 3) {
            captureIfRequested(u"ru_04_split_guard_dark.png"_s);
            if (auto* picker = window->findChild<QObject*>(u"processPickerModal"_s)) {
                picker->setProperty("open", true);
                captureIfRequested(u"ru_08_process_picker.png"_s);
                picker->setProperty("open", false);
            }
        }
        if (page == 4) captureIfRequested(u"ru_05_diagnostics_dark.png"_s);
        if (page == 6) captureIfRequested(u"ru_06_settings_dark.png"_s);
    }

    // Verify unfiltered allProfilesModel stays unaffected when profileModel is filtered
    controller.profileModel()->setSearchQuery(u"Tokyo"_s);
    QCOMPARE(controller.profileModel()->rowCount(), 1);
    QCOMPARE(controller.allProfilesModel()->rowCount(), 2);
    controller.profileModel()->setSearchQuery(QString{});
    QCOMPARE(controller.profileModel()->rowCount(), 2);

    // Verify LogListModel monotonic seq deduplication and level filtering
    const int beforeLogs = controller.logModel()->rowCount();
    lethe::log::info(u"SmokeTest"_s, u"Unique smoke test marker 1"_s);
    lethe::log::warning(u"SmokeTest"_s, u"Unique smoke test marker 2"_s);
    QTest::qWait(50);
    QVERIFY(controller.logModel()->rowCount() >= beforeLogs + 2);
    controller.logModel()->setSearchQuery(u"Unique smoke test marker"_s);
    QCOMPARE(controller.logModel()->rowCount(), 2);
    controller.logModel()->setMinLevel(static_cast<int>(lethe::log::Level::Warning));
    QCOMPARE(controller.logModel()->rowCount(), 1);
    controller.logModel()->setMinLevel(0);
    controller.logModel()->setSearchQuery(QString{});

    // Open and close every modal Popup to verify zero runtime QML warnings
    for (const QString& modalName : {
             u"importModal"_s,
             u"exportQrModal"_s,
             u"keyWorkbenchModal"_s,
             u"processPickerModal"_s,
         }) {
        auto* modalObj = window->findChild<QObject*>(modalName);
        QVERIFY2(modalObj != nullptr, qPrintable(u"Missing modal: "_s + modalName));
        if (modalName == u"exportQrModal"_s) {
            modalObj->setProperty("profileId", p1);
        }
        modalObj->setProperty("open", true);
        QTest::qWait(100);
        modalObj->setProperty("open", false);
        QTest::qWait(80);
    }

    controller.setTheme(u"light"_s);
    window->setProperty("currentPage", 0);
    QTest::qWait(120);
    captureIfRequested(u"ru_07_overview_light.png"_s);

    // Switch back to English live to verify clean round-trip
    controller.setLanguage(u"en"_s);
    QCOMPARE(controller.connectionStateText(), u"Connected"_s);

    controller.disconnectTunnel();
    QTRY_VERIFY_WITH_TIMEOUT(!controller.isConnected(), 2000);

    for (const auto& w : qmlWarnings) {
        qWarning().noquote() << "QML Warning:" << w.toString();
    }
    QCOMPARE(qmlWarnings.size(), 0);
}

QTEST_MAIN(LetheQmlSmokeTest)
