#include "common/ipc/ipc_protocol.h"
#include "common/logging/logger.h"
#include "daemon/core/tunnel_daemon.h"
#include "daemon/ipc/daemon_ipc_server.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QSocketNotifier>

#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

int g_sigPipe[2] = {-1, -1};

void handlePosixSignal(int) {
    if (g_sigPipe[1] >= 0) {
        const char b = 1;
        const auto ignored = ::write(g_sigPipe[1], &b, 1);
        (void)ignored;
    }
}

bool daemonizeBeforeQt() {
    const pid_t pid = ::fork();
    if (pid < 0) {
        return false;
    }
    if (pid > 0) {
        ::_exit(0);
    }
    (void)::setsid();
    const pid_t pid2 = ::fork();
    if (pid2 < 0) {
        ::_exit(1);
    }
    if (pid2 > 0) {
        ::_exit(0);
    }
    (void)::chdir("/");
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull >= 0) {
        ::dup2(devnull, STDIN_FILENO);
        ::dup2(devnull, STDOUT_FILENO);
        ::dup2(devnull, STDERR_FILENO);
        if (devnull > STDERR_FILENO) {
            ::close(devnull);
        }
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--daemonize") == 0 || std::strcmp(argv[i], "-d") == 0) {
            if (!daemonizeBeforeQt()) {
                return 1;
            }
            break;
        }
    }

    QCoreApplication app(argc, argv);
    app.setApplicationName(u"lethed"_s);
    app.setApplicationVersion(QString::fromLatin1(LETHE_VERSION_STR));

    QCommandLineParser parser;
    parser.setApplicationDescription(u"Lethe AmneziaWG privileged tunnel service"_s);
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption socketOpt({u"s"_s, u"socket"_s}, u"Unix domain socket path"_s, u"path"_s);
    QCommandLineOption userOpt({u"u"_s, u"user"_s}, u"Run in user session socket mode"_s);
    QCommandLineOption daemonizeOpt({u"d"_s, u"daemonize"_s}, u"Detach into background service"_s);
    parser.addOption(socketOpt);
    parser.addOption(userOpt);
    parser.addOption(daemonizeOpt);
    parser.process(app);

    QString socketPath = parser.value(socketOpt);
    if (socketPath.isEmpty()) {
        socketPath = (parser.isSet(userOpt) || ::geteuid() != 0)
            ? lethe::ipc::userDaemonSocketPath()
            : lethe::ipc::systemDaemonSocketPath();
    }

    if (::geteuid() == 0) {
        lethe::log::Logger::instance().setLogFilePath(u"/var/log/lethed.log"_s);
    }

    lethe::daemon::TunnelDaemon daemon;
    lethe::daemon::DaemonIpcServer server(&daemon);

    if (auto res = server.start(socketPath); !res) {
        qCritical().noquote() << res.error();
        return 1;
    }

    if (::pipe2(g_sigPipe, O_NONBLOCK | O_CLOEXEC) == 0) {
        std::signal(SIGINT, handlePosixSignal);
        std::signal(SIGTERM, handlePosixSignal);
        auto* notifier = new QSocketNotifier(g_sigPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(notifier, &QSocketNotifier::activated, &app, [&, notifier]() {
            notifier->setEnabled(false);
            char b = 0;
            while (::read(g_sigPipe[0], &b, 1) > 0) {}
            lethe::log::info(u"Daemon"_s, u"Shutdown signal received, tearing down active tunnel"_s);
            (void)daemon.deactivate();
            server.stop();
            app.quit();
        });
    }

    const int rc = app.exec();
    std::signal(SIGINT, SIG_DFL);
    std::signal(SIGTERM, SIG_DFL);
    if (g_sigPipe[0] >= 0) { ::close(g_sigPipe[0]); g_sigPipe[0] = -1; }
    if (g_sigPipe[1] >= 0) { ::close(g_sigPipe[1]); g_sigPipe[1] = -1; }
    return rc;
}
