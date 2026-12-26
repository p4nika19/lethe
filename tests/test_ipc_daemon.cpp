#include "client/core/managers/daemon_client.h"
#include "common/crypto/keys.h"
#include "common/ipc/ipc_protocol.h"
#include "common/protocol/awg_presets.h"
#include "daemon/core/tunnel_daemon.h"
#include "daemon/ipc/daemon_ipc_server.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>

#include <sys/stat.h>
#include <unistd.h>

#include <gtest/gtest.h>

using namespace Qt::StringLiterals;

TEST(IpcDaemon, EndToEndLifecycleHandshakeTelemetryAndTeardown) {
    int argc = 1;
    char arg0[] = "lethe_ipc_test";
    char* argv[] = {arg0};
    QCoreApplication* existing = QCoreApplication::instance();
    std::unique_ptr<QCoreApplication> ownedApp;
    if (!existing) {
        ownedApp = std::make_unique<QCoreApplication>(argc, argv);
    }

    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QString sockPath = tmp.filePath(u"test-lethed.sock"_s);

    lethe::daemon::TunnelDaemon daemon;
    lethe::daemon::DaemonIpcServer server(&daemon);
    const auto startRes = server.start(sockPath);
    ASSERT_TRUE(startRes.has_value()) << startRes.error().toStdString();

    struct stat sockSt {};
    ASSERT_EQ(::lstat(QFile::encodeName(sockPath).constData(), &sockSt), 0);
    EXPECT_TRUE(S_ISSOCK(sockSt.st_mode));
    if (::geteuid() != 0) {
        EXPECT_EQ(sockSt.st_mode & 0777U, 0600U);
    }

    lethe::core::DaemonClient client;
    ASSERT_TRUE(client.connectToSocket(sockPath, 2000));

    // Ping & Doctor
    auto ping = client.sendCommandSync(u"ping"_s);
    ASSERT_TRUE(ping.has_value()) << ping.error().toStdString();
    EXPECT_EQ(ping->value(u"version"_s).toString(), QString::fromLatin1(LETHE_VERSION_STR));

    auto doctor = client.sendCommandSync(u"doctor"_s);
    ASSERT_TRUE(doctor.has_value());
    EXPECT_FALSE(lethe::ipc::DoctorReport::fromJson(*doctor).checks.isEmpty());

    // Prepare valid AWG 3.1 activation request in simulation mode
    auto ckp = lethe::crypto::generateKeyPair();
    auto skp = lethe::crypto::generateKeyPair();
    lethe::ipc::ActivateRequest req;
    req.profileId = u"ipc-test-profile"_s;
    req.interfaceName = u"lethe9"_s;
    req.simulateBackend = true;
    req.config.name = u"IPC Simulated AWG 3.1"_s;
    req.config.iface.privateKey = ckp->privateKeyB64;
    req.config.iface.addresses = {u"10.8.9.2/32"_s};
    req.config.iface.dnsServers = {u"1.1.1.1"_s};
    req.config.iface.mtu = 1320;
    req.config.iface.obfuscation = lethe::protocol::generateRandomizedParams(
        lethe::protocol::ProtocolVersion::Awg31);
    req.config.peer.publicKey = skp->publicKeyB64;
    req.config.peer.endpointHost = u"198.51.100.77"_s;
    req.config.peer.endpointPort = 55424;
    req.killSwitch.enabled = true;

    bool sawConnected = false;
    bool sawTraffic = false;
    QObject::connect(&client, &lethe::core::DaemonClient::stateEventReceived,
                     [&](const lethe::ipc::TelemetrySnapshot& snap) {
                         if (snap.state == lethe::ipc::TunnelState::Connected) {
                             sawConnected = true;
                         }
                     });
    QObject::connect(&client, &lethe::core::DaemonClient::telemetryEventReceived,
                     [&](const lethe::ipc::TelemetrySnapshot& snap) {
                         if (snap.rxBytes > 0 && snap.txBytes > 0) {
                             sawTraffic = true;
                         }
                     });

    auto act = client.sendCommandSync(u"activate"_s, req.toJson());
    ASSERT_TRUE(act.has_value()) << act.error().toStdString();

    // Pump event loop until simulated handshake completes and telemetry ticks
    QElapsedTimer timer;
    timer.start();
    while ((!sawConnected || !sawTraffic) && timer.elapsed() < 3500) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }

    EXPECT_TRUE(sawConnected);
    EXPECT_TRUE(sawTraffic);

    auto status = client.sendCommandSync(u"status"_s);
    ASSERT_TRUE(status.has_value());
    const auto snap = lethe::ipc::TelemetrySnapshot::fromJson(*status);
    EXPECT_EQ(snap.state, lethe::ipc::TunnelState::Connected);
    EXPECT_EQ(snap.protocolVersion, u"AWG 3.1"_s);
    EXPECT_TRUE(snap.killSwitchArmed);
    EXPECT_GT(snap.rxBytes, 0ULL);

    auto deact = client.sendCommandSync(u"deactivate"_s);
    ASSERT_TRUE(deact.has_value());
    EXPECT_EQ(lethe::ipc::TelemetrySnapshot::fromJson(*deact).state,
              lethe::ipc::TunnelState::Disconnected);

    // Invalid interfaceName must be rejected by daemon activate validation
    lethe::ipc::ActivateRequest badReq = req;
    badReq.interfaceName = u"../bad;if"_s;
    EXPECT_FALSE(client.sendCommandSync(u"activate"_s, badReq.toJson()).has_value());

    // Negative rxBytes/txBytes in malformed JSON must clamp safely to 0
    QJsonObject badSnapJson;
    badSnapJson.insert(u"rxBytes"_s, -500);
    badSnapJson.insert(u"txBytes"_s, -1);
    const auto clamped = lethe::ipc::TelemetrySnapshot::fromJson(badSnapJson);
    EXPECT_EQ(clamped.rxBytes, 0ULL);
    EXPECT_EQ(clamped.txBytes, 0ULL);

    server.stop();
}
