#include "client/core/import_export/config_importer.h"
#include "client/core/managers/daemon_client.h"
#include "client/core/managers/profile_manager.h"
#include "client/core/models/app_settings.h"
#include "common/crypto/keys.h"
#include "common/ipc/ipc_protocol.h"
#include "common/protocol/awg_config.h"
#include "common/protocol/awg_presets.h"
#include "common/protocol/vpn_uri.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QTextStream>

#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <iostream>
#include <string>

using namespace Qt::StringLiterals;

namespace {

void printUsage(QTextStream& out) {
    out << "lethe-ctl " << LETHE_VERSION_STR << " — AmneziaWG CLI\n\n"
        << "Global options:\n"
        << "  --passphrase <pw>              Vault master passphrase (or set LETHE_VAULT_PASSPHRASE)\n\n"
        << "Commands:\n"
        << "  status                         Show active tunnel telemetry from lethed\n"
        << "  doctor                         Inspect Linux dependencies via lethed\n"
        << "  profiles                       List tunnel profiles stored in encrypted vault\n"
        << "  up <name|id> [--simulate]      Connect a saved profile\n"
        << "  down                           Disconnect active tunnel\n"
        << "  import <file|vpn://>           Import .conf, vpn:// URI, or QR image into vault\n"
        << "  export <name|id> [--uri|--conf] Export profile as vpn:// or .conf\n"
        << "  validate <file|vpn://>         Parse and validate AWG 1.0–3.1 configuration\n"
        << "  keygen [--awg31]               Generate X25519 keypair, PSK, and optional AWG 3.1 params\n";
}

QString readPassphraseInteractive(QTextStream& err) {
    err << "Vault passphrase: ";
    err.flush();

    termios oldt{};
    const bool hasTerm = (::tcgetattr(STDIN_FILENO, &oldt) == 0);
    if (hasTerm) {
        termios newt = oldt;
        newt.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        (void)::tcsetattr(STDIN_FILENO, TCSANOW, &newt);
    }

    std::string line;
    const bool ok = static_cast<bool>(std::getline(std::cin, line));
    if (hasTerm) {
        (void)::tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    }
    err << "\n";
    err.flush();

    QByteArray raw(line.data(), static_cast<qsizetype>(line.size()));
    if (!line.empty()) {
        std::fill(line.begin(), line.end(), '\0');
        line.clear();
    }
    QString passphrase = ok ? QString::fromUtf8(raw) : QString{};
    lethe::crypto::secureWipe(raw);
    return passphrase;
}

bool loadAndUnlockVault(lethe::core::ProfileManager& pm, QString& passphrase, QTextStream& err) {
    if (auto res = pm.load(); !res) {
        err << "Vault error: " << (pm.hasLoadError() ? pm.loadError() : res.error()) << "\n";
        lethe::crypto::secureWipe(passphrase);
        return false;
    }

    if (pm.isLocked()) {
        if (passphrase.isEmpty()) {
            passphrase = qEnvironmentVariable("LETHE_VAULT_PASSPHRASE");
        }
        if (passphrase.isEmpty() && ::isatty(STDIN_FILENO) != 0) {
            passphrase = readPassphraseInteractive(err);
        }
        if (passphrase.isEmpty()) {
            err << "Vault is passphrase-locked. Pass --passphrase <pw>, set LETHE_VAULT_PASSPHRASE, "
                << "or run interactively.\n";
            return false;
        }

        auto unlockRes = pm.unlock(passphrase);
        lethe::crypto::secureWipe(passphrase);
        if (!unlockRes) {
            err << "Vault unlock failed: "
                << (pm.hasLoadError() ? pm.loadError() : unlockRes.error()) << "\n";
            return false;
        }
    } else {
        lethe::crypto::secureWipe(passphrase);
    }

    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName(u"Lethe"_s);
    app.setOrganizationName(u"Lethe"_s);
    app.setApplicationVersion(QString::fromLatin1(LETHE_VERSION_STR));

    QTextStream out(stdout);
    QTextStream err(stderr);

    const QStringList rawArgs = app.arguments();
    QStringList args;
    args.reserve(rawArgs.size());
    QString cliPassphrase;

    for (qsizetype i = 0; i < rawArgs.size(); ++i) {
        if (i > 0 && rawArgs[i] == u"--passphrase"_s) {
            if (i + 1 >= rawArgs.size()) {
                err << "Missing value for --passphrase\n";
                return 2;
            }
            cliPassphrase = rawArgs[++i];
            continue;
        }
        if (i > 0 && rawArgs[i].startsWith(u"--passphrase="_s)) {
            cliPassphrase = rawArgs[i].mid(13);
            continue;
        }
        args.append(rawArgs[i]);
    }

    struct PassphraseWiper {
        QString& ref;
        ~PassphraseWiper() { lethe::crypto::secureWipe(ref); }
    } passphraseWiper{cliPassphrase};

    if (args.size() < 2 || args[1] == u"-h"_s || args[1] == u"--help"_s) {
        printUsage(out);
        return 0;
    }
    if (args[1] == u"-v"_s || args[1] == u"--version"_s) {
        out << "lethe-ctl " << LETHE_VERSION_STR << "\n";
        return 0;
    }

    auto findProfile = [](const lethe::core::ProfileManager& pm, const QString& key)
        -> std::optional<lethe::core::TunnelProfile> {
        if (auto p = pm.findById(key)) return p;
        if (auto p = pm.findByName(key)) return p;
        if (key.size() >= 4) {
            for (const auto& p : pm.profiles()) {
                if (p.id.startsWith(key, Qt::CaseInsensitive)) {
                    return p;
                }
            }
        }
        return std::nullopt;
    };

    const QString& cmd = args[1];

    if (cmd == u"keygen"_s) {
        auto kp = lethe::crypto::generateKeyPair();
        auto psk = lethe::crypto::generateRandomKey32B64();
        if (!kp || !psk) {
            err << "Key generation failed\n";
            return 1;
        }
        out << "PrivateKey   : " << kp->privateKeyB64 << "\n"
            << "PublicKey    : " << kp->publicKeyB64 << "\n"
            << "Fingerprint  : " << lethe::crypto::keyFingerprint(kp->publicKeyB64) << "\n"
            << "PresharedKey : " << *psk << "\n";
        if (args.contains(u"--awg31"_s)) {
            const auto obf = lethe::protocol::generateRandomizedParams(lethe::protocol::ProtocolVersion::Awg31);
            out << "\n# Suggested AmneziaWG 3.1 Parameters\n"
                << "Jc = " << obf.jc.value_or(0) << "\n"
                << "Jmin = " << obf.jmin.value_or(0) << "\n"
                << "Jmax = " << obf.jmax.value_or(0) << "\n"
                << "S1 = " << obf.s1.value_or(0) << "\n"
                << "S2 = " << obf.s2.value_or(0) << "\n"
                << "S3 = " << obf.s3.value_or(0) << "\n"
                << "S4 = " << obf.s4.value_or(0) << "\n"
                << "H1 = " << obf.h1 << "\n"
                << "H2 = " << obf.h2 << "\n"
                << "H3 = " << obf.h3 << "\n"
                << "H4 = " << obf.h4 << "\n"
                << "HeaderProtectionKey = " << obf.headerProtectionKey << "\n"
                << "ContentPaddingAddition = " << obf.contentPaddingAddition << "\n"
                << "RandomTrailers = " << obf.randomTrailers << "\n"
                << "DisableCookies = " << obf.disableCookies << "\n";
        }
        return 0;
    }

    if (cmd == u"validate"_s) {
        if (args.size() < 3) {
            err << "Usage: lethe-ctl validate <file|vpn://>\n";
            return 2;
        }
        const QString& target = args[2];
        const auto imported = QFileInfo::exists(target)
            ? lethe::core::ConfigImporter::importFromFile(target)
            : lethe::core::ConfigImporter::importFromText(target);
        if (!imported) {
            err << "Parse error: " << imported.error() << "\n";
            return 1;
        }
        const auto rep = imported->config.validate();
        out << "Name            : " << imported->config.name << "\n"
            << "Protocol        : " << lethe::protocol::versionToDisplay(rep.detectedVersion) << "\n"
            << "Endpoint        : " << imported->config.peer.endpointString() << "\n"
            << "Packet Anatomy  : Init=" << rep.anatomy.initBytes
            << "B Resp=" << rep.anatomy.responseBytes
            << "B Cookie=" << rep.anatomy.cookieBytes
            << "B DataHdr=" << rep.anatomy.transportOverheadBytes << "B\n"
            << "Recommended MTU : " << rep.anatomy.recommendedMtu << "\n"
            << "Status          : " << (rep.valid ? "VALID" : "INVALID") << "\n";
        for (const auto& e : rep.errorMessages()) {
            out << "  [ERROR] " << e << "\n";
        }
        for (const auto& w : rep.warningMessages()) {
            out << "  [WARN]  " << w << "\n";
        }
        return rep.valid ? 0 : 1;
    }

    if (cmd == u"profiles"_s || cmd == u"import"_s || cmd == u"export"_s) {
        lethe::core::ProfileManager pm;
        if (!loadAndUnlockVault(pm, cliPassphrase, err)) {
            return 1;
        }

        if (cmd == u"profiles"_s) {
            if (pm.profiles().isEmpty()) {
                out << "No profiles in vault.\n";
                return 0;
            }
            for (const auto& p : pm.profiles()) {
                out << p.id.left(8) << "  "
                    << lethe::protocol::versionToTag(p.config.detectVersion()).leftJustified(8) << "  "
                    << p.config.name.leftJustified(26) << "  "
                    << p.config.peer.endpointString() << "\n";
            }
            return 0;
        }

        if (cmd == u"import"_s) {
            if (args.size() < 3) {
                err << "Usage: lethe-ctl import <file|vpn://>\n";
                return 2;
            }
            const QString& target = args[2];
            const auto imported = QFileInfo::exists(target)
                ? lethe::core::ConfigImporter::importFromFile(target)
                : lethe::core::ConfigImporter::importFromText(target);
            if (!imported) {
                err << "Import failed: " << imported.error() << "\n";
                return 1;
            }
            const auto saved = pm.addProfile(imported->config);
            if (saved.id.isEmpty()) {
                err << "Vault save failed: "
                    << (!pm.lastSaveError().isEmpty() ? pm.lastSaveError() : u"Unknown vault error"_s)
                    << "\n";
                return 1;
            }
            out << "Imported '" << saved.config.name << "' (id=" << saved.id << ", "
                << lethe::protocol::versionToTag(saved.config.detectVersion()) << ")\n";
            return 0;
        }

        if (cmd == u"export"_s) {
            if (args.size() < 3) {
                err << "Usage: lethe-ctl export <name|id> [--uri|--conf]\n";
                return 2;
            }
            auto p = findProfile(pm, args[2]);
            if (!p) {
                err << "Profile not found: " << args[2] << "\n";
                return 1;
            }
            if (args.contains(u"--uri"_s)) {
                auto uri = lethe::protocol::encodeVpnUri(p->config);
                if (!uri) {
                    err << uri.error() << "\n";
                    return 1;
                }
                out << *uri << "\n";
            } else {
                out << lethe::protocol::serializeWgConf(p->config);
            }
            return 0;
        }
    }

    // Commands requiring lethed daemon
    lethe::core::DaemonClient client;
    if (!client.connectAuto(1500)) {
        err << "Could not connect to lethed daemon (tried /run/lethed/daemon.sock and user runtime socket).\n";
        return 1;
    }

    if (cmd == u"status"_s) {
        auto rep = client.sendCommandSync(u"status"_s);
        if (!rep) {
            err << rep.error() << "\n";
            return 1;
        }
        const auto s = lethe::ipc::TelemetrySnapshot::fromJson(*rep);
        out << "State      : " << lethe::ipc::stateToString(s.state) << "\n"
            << "Profile    : " << (s.activeProfileName.isEmpty() ? u"—"_s : s.activeProfileName) << "\n"
            << "Backend    : " << (s.backendName.isEmpty() ? u"idle"_s : s.backendName) << "\n"
            << "Interface  : " << (s.interfaceName.isEmpty() ? u"—"_s : s.interfaceName) << "\n"
            << "Endpoint   : " << (s.endpoint.isEmpty() ? u"—"_s : s.endpoint) << "\n"
            << "Protocol   : " << (s.protocolVersion.isEmpty() ? u"—"_s : s.protocolVersion) << "\n"
            << "RX / TX    : " << s.rxBytes << " B / " << s.txBytes << " B\n"
            << "KillSwitch : " << (s.killSwitchArmed ? "armed" : "idle") << "\n";
        return 0;
    }

    if (cmd == u"doctor"_s) {
        auto rep = client.sendCommandSync(u"doctor"_s);
        if (!rep) {
            err << rep.error() << "\n";
            return 1;
        }
        const auto doc = lethe::ipc::DoctorReport::fromJson(*rep);
        for (const auto& c : doc.checks) {
            out << (c.ok ? "[ OK ] " : "[WARN] ") << c.name.leftJustified(26) << "  " << c.detail << "\n";
        }
        return 0;
    }

    if (cmd == u"down"_s) {
        auto rep = client.sendCommandSync(u"deactivate"_s);
        if (!rep) {
            err << rep.error() << "\n";
            return 1;
        }
        out << "Tunnel disconnected.\n";
        return 0;
    }

    if (cmd == u"up"_s) {
        if (args.size() < 3) {
            err << "Usage: lethe-ctl up <name|id> [--simulate]\n";
            return 2;
        }
        lethe::core::ProfileManager pm;
        if (!loadAndUnlockVault(pm, cliPassphrase, err)) {
            return 1;
        }
        auto p = findProfile(pm, args[2]);
        if (!p) {
            err << "Profile not found: " << args[2] << "\n";
            return 1;
        }
        const auto settings = lethe::core::AppSettings::load();
        lethe::ipc::ActivateRequest req;
        req.profileId = p->id;
        req.interfaceName = settings.interfaceName;
        req.config = p->config;
        req.splitTunnel = settings.splitTunnel;
        req.killSwitch = settings.killSwitch;
        req.simulateBackend = args.contains(u"--simulate"_s) || settings.simulationMode;

        auto rep = client.sendCommandSync(u"activate"_s, req.toJson(), 8000);
        if (!rep) {
            err << "Activation failed: " << rep.error() << "\n";
            return 1;
        }
        out << "Activated '" << p->config.name << "' on " << req.interfaceName << "\n";
        return 0;
    }

    err << "Unknown command: " << cmd << "\n";
    printUsage(err);
    return 2;
}
