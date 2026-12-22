#include "client/core/managers/profile_manager.h"

#include "common/crypto/keys.h"
#include "common/logging/logger.h"
#include "common/protocol/awg_presets.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace lethe::core {

using namespace Qt::StringLiterals;

ProfileManager::ProfileManager(QObject* parent)
    : QObject(parent), m_vaultPath(defaultVaultPath()) {}

QString ProfileManager::defaultVaultPath() {
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(dataDir.isEmpty() ? QDir::homePath() + u"/.local/share/lethe"_s : dataDir)
        .filePath(u"vault.lthv"_s);
}

void ProfileManager::setVaultPath(const QString& path) {
    m_vaultPath = path.isEmpty() ? defaultVaultPath() : path;
}

QByteArray ProfileManager::serializeProfilesJson() const {
    QJsonArray arr;
    for (const auto& p : m_profiles) {
        arr.append(p.toJson());
    }
    const QJsonObject root{
        {u"schema"_s, 1},
        {u"updatedAtMs"_s, QDateTime::currentMSecsSinceEpoch()},
        {u"profiles"_s, arr},
    };
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

std::expected<QList<TunnelProfile>, QString> ProfileManager::deserializeProfilesJson(
    const QByteArray& bytes) const {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return std::unexpected(u"Corrupted vault JSON: %1"_s.arg(err.errorString()));
    }
    QList<TunnelProfile> list;
    for (const auto& item : doc.object().value(u"profiles"_s).toArray()) {
        list.append(TunnelProfile::fromJson(item.toObject()));
    }
    return list;
}

std::expected<void, QString> ProfileManager::load(const QString& passphrase) {
    QFile f(m_vaultPath);
    if (!f.exists()) {
        m_profiles.clear();
        m_locked = false;
        m_keyMode = crypto::VaultKeyMode::MachineBound;
        emit profilesChanged();
        emit lockStateChanged(false);
        return {};
    }

    if (!f.open(QIODevice::ReadOnly)) {
        return std::unexpected(u"Unable to read vault '%1': %2"_s.arg(m_vaultPath, f.errorString()));
    }

    const QByteArray raw = f.readAll();
    f.close();

    auto meta = crypto::VaultCrypto::inspectHeader(raw);
    if (!meta) {
        return std::unexpected(meta.error());
    }
    m_keyMode = meta->keyMode;

    if (m_keyMode == crypto::VaultKeyMode::PassphraseArgon2 && passphrase.isEmpty()) {
        m_locked = true;
        m_profiles.clear();
        emit lockStateChanged(true);
        emit profilesChanged();
        return {};
    }

    auto decrypted = crypto::VaultCrypto::decrypt(raw, passphrase);
    if (!decrypted) {
        if (m_keyMode == crypto::VaultKeyMode::PassphraseArgon2) {
            m_locked = true;
            emit lockStateChanged(true);
        }
        return std::unexpected(decrypted.error());
    }

    auto parsed = deserializeProfilesJson(*decrypted);
    crypto::secureWipe(*decrypted);
    if (!parsed) {
        return std::unexpected(parsed.error());
    }

    m_profiles = std::move(*parsed);
    m_activePassphrase = passphrase;
    m_locked = false;
    log::info(u"Vault"_s, u"Loaded %1 encrypted tunnel profile(s)"_s.arg(m_profiles.size()));
    emit lockStateChanged(false);
    emit profilesChanged();
    return {};
}

std::expected<void, QString> ProfileManager::unlock(const QString& passphrase) {
    return load(passphrase);
}

std::expected<void, QString> ProfileManager::setMasterPassphrase(const QString& newPassphrase) {
    if (newPassphrase.size() < 6) {
        return std::unexpected(u"Master passphrase must be at least 6 characters"_s);
    }
    m_keyMode = crypto::VaultKeyMode::PassphraseArgon2;
    m_activePassphrase = newPassphrase;
    auto res = save();
    if (!res) {
        return res;
    }
    log::info(u"Vault"_s, u"Vault re-encrypted with Argon2id + XChaCha20-Poly1305 passphrase protection"_s);
    emit lockStateChanged(false);
    return {};
}

std::expected<void, QString> ProfileManager::clearMasterPassphrase() {
    m_keyMode = crypto::VaultKeyMode::MachineBound;
    m_activePassphrase.clear();
    auto res = save();
    if (!res) {
        return res;
    }
    log::info(u"Vault"_s, u"Vault switched to seamless machine-bound encryption"_s);
    emit lockStateChanged(false);
    return {};
}

std::expected<void, QString> ProfileManager::save() const {
    if (m_locked) {
        return std::unexpected(u"Cannot save locked vault"_s);
    }
    QFileInfo fi(m_vaultPath);
    QDir().mkpath(fi.absolutePath());

    QByteArray json = serializeProfilesJson();
    auto encrypted = crypto::VaultCrypto::encrypt(json, m_keyMode, m_activePassphrase);
    crypto::secureWipe(json);
    if (!encrypted) {
        return std::unexpected(encrypted.error());
    }

    QSaveFile f(m_vaultPath);
    if (!f.open(QIODevice::WriteOnly)) {
        return std::unexpected(u"Cannot write vault '%1': %2"_s.arg(m_vaultPath, f.errorString()));
    }
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    f.write(*encrypted);
    if (!f.commit()) {
        return std::unexpected(u"Failed to atomically commit vault '%1'"_s.arg(m_vaultPath));
    }
    return {};
}

std::optional<TunnelProfile> ProfileManager::findById(const QString& id) const {
    for (const auto& p : m_profiles) {
        if (p.id == id) {
            return p;
        }
    }
    return std::nullopt;
}

std::optional<TunnelProfile> ProfileManager::findByName(const QString& name) const {
    for (const auto& p : m_profiles) {
        if (p.config.name.compare(name.trimmed(), Qt::CaseInsensitive) == 0) {
            return p;
        }
    }
    return std::nullopt;
}

TunnelProfile ProfileManager::addProfile(const protocol::TunnelConfig& cfg, const QString& group) {
    TunnelProfile profile = TunnelProfile::createNew(cfg, group);
    m_profiles.append(profile);
    (void)save();
    log::info(u"Vault"_s, u"Added profile '%1' (%2)"_s.arg(
        profile.config.name, protocol::versionToTag(profile.config.detectVersion())));
    emit profilesChanged();
    return profile;
}

std::expected<void, QString> ProfileManager::updateProfile(const TunnelProfile& updated) {
    for (auto& p : m_profiles) {
        if (p.id == updated.id) {
            p = updated;
            if (auto res = save(); !res) {
                return res;
            }
            emit profilesChanged();
            return {};
        }
    }
    return std::unexpected(u"Profile not found: %1"_s.arg(updated.id));
}

bool ProfileManager::removeProfile(const QString& id) {
    for (qsizetype i = 0; i < m_profiles.size(); ++i) {
        if (m_profiles[i].id == id) {
            const QString removedName = m_profiles[i].config.name;
            m_profiles.removeAt(i);
            (void)save();
            log::info(u"Vault"_s, u"Removed profile '%1'"_s.arg(removedName));
            emit profilesChanged();
            return true;
        }
    }
    return false;
}

std::optional<TunnelProfile> ProfileManager::duplicateProfile(const QString& id) {
    auto existing = findById(id);
    if (!existing) {
        return std::nullopt;
    }
    protocol::TunnelConfig copy = existing->config;
    copy.name = existing->config.name + u" (Copy)"_s;
    return addProfile(copy, existing->group);
}

bool ProfileManager::toggleFavorite(const QString& id) {
    for (auto& p : m_profiles) {
        if (p.id == id) {
            p.favorite = !p.favorite;
            (void)save();
            emit profilesChanged();
            return true;
        }
    }
    return false;
}

bool ProfileManager::toggleFailoverMember(const QString& id) {
    for (auto& p : m_profiles) {
        if (p.id == id) {
            p.failoverMember = !p.failoverMember;
            (void)save();
            emit profilesChanged();
            return true;
        }
    }
    return false;
}

void ProfileManager::updatePing(const QString& id, int pingMs) {
    for (auto& p : m_profiles) {
        if (p.id == id) {
            if (p.lastPingMs == pingMs) {
                return;
            }
            p.lastPingMs = pingMs;
            emit profilePingChanged(id, pingMs);
            return;
        }
    }
}

void ProfileManager::recordTransfer(const QString& id, quint64 rxDelta, quint64 txDelta) {
    for (auto& p : m_profiles) {
        if (p.id == id) {
            p.totalRxBytes += rxDelta;
            p.totalTxBytes += txDelta;
            p.lastUsedAtMs = QDateTime::currentMSecsSinceEpoch();
            return;
        }
    }
}

TunnelProfile ProfileManager::createSampleLabProfile() {
    auto clientKeys = crypto::generateKeyPair();
    auto serverKeys = crypto::generateKeyPair();
    auto psk = crypto::generateRandomKey32B64();

    protocol::TunnelConfig cfg;
    cfg.name = u"Frankfurt · AWG 3.1 Lab"_s;
    cfg.iface.privateKey = clientKeys ? clientKeys->privateKeyB64 : QString{};
    cfg.iface.addresses = {u"10.8.1.2/32"_s};
    cfg.iface.dnsServers = {u"1.1.1.1"_s, u"9.9.9.9"_s};
    cfg.iface.mtu = 1320;
    cfg.iface.obfuscation = protocol::generateRandomizedParams(protocol::ProtocolVersion::Awg31);

    cfg.peer.publicKey = serverKeys ? serverKeys->publicKeyB64 : QString{};
    cfg.peer.presharedKey = psk ? *psk : QString{};
    cfg.peer.endpointHost = u"198.51.100.42"_s;
    cfg.peer.endpointPort = 55424;
    cfg.peer.allowedIps = {u"0.0.0.0/0"_s, u"::/0"_s};
    cfg.peer.persistentKeepalive = u"25-35"_s;

    return addProfile(cfg, u"Lab"_s);
}

std::expected<void, QString> ProfileManager::exportEncryptedBackup(
    const QString& filePath,
    const QString& passphrase) const {
    if (passphrase.size() < 6) {
        return std::unexpected(u"Backup passphrase must be at least 6 characters"_s);
    }
    QByteArray json = serializeProfilesJson();
    auto blob = crypto::VaultCrypto::encrypt(json, crypto::VaultKeyMode::PassphraseArgon2, passphrase);
    crypto::secureWipe(json);
    if (!blob) {
        return std::unexpected(blob.error());
    }
    QSaveFile f(filePath);
    if (!f.open(QIODevice::WriteOnly)) {
        return std::unexpected(u"Cannot write backup file '%1'"_s.arg(filePath));
    }
    f.write(*blob);
    if (!f.commit()) {
        return std::unexpected(u"Failed to finalize backup file"_s);
    }
    return {};
}

std::expected<int, QString> ProfileManager::importEncryptedBackup(
    const QString& filePath,
    const QString& passphrase) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        return std::unexpected(u"Cannot open backup file '%1'"_s.arg(filePath));
    }
    auto decrypted = crypto::VaultCrypto::decrypt(f.readAll(), passphrase);
    if (!decrypted) {
        return std::unexpected(decrypted.error());
    }
    auto list = deserializeProfilesJson(*decrypted);
    crypto::secureWipe(*decrypted);
    if (!list) {
        return std::unexpected(list.error());
    }
    int added = 0;
    for (const auto& item : *list) {
        if (!findById(item.id)) {
            m_profiles.append(item);
            ++added;
        }
    }
    (void)save();
    emit profilesChanged();
    return added;
}

} // namespace lethe::core
