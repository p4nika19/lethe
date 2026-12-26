#include "client/core/managers/profile_manager.h"

#include "common/crypto/keys.h"
#include "common/logging/logger.h"
#include "common/protocol/awg_presets.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDevice>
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

ProfileManager::~ProfileManager() {
    m_cachedKey.clear();
    wipeProfilesInMemory();
}

void ProfileManager::wipeProfileSecrets(TunnelProfile& profile) {
    crypto::secureWipe(profile.config.iface.privateKey);
    crypto::secureWipe(profile.config.peer.presharedKey);
    crypto::secureWipe(profile.config.iface.obfuscation.headerProtectionKey);
}

void ProfileManager::wipeProfilesInMemory() {
    for (auto& p : m_profiles) {
        wipeProfileSecrets(p);
    }
    m_profiles.clear();
}

QString ProfileManager::defaultVaultPath() {
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(dataDir.isEmpty() ? QDir::homePath() + u"/.local/share/lethe"_s : dataDir)
        .filePath(u"vault.lthv"_s);
}

void ProfileManager::setVaultPath(const QString& path) {
    const QString resolved = path.isEmpty() ? defaultVaultPath() : path;
    if (m_vaultPath != resolved) {
        m_vaultPath = resolved;
        m_cachedKey.clear();
        m_loadError.clear();
        m_lastSaveError.clear();
        m_transferStatsDirty = false;
    }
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

std::expected<void, QString> ProfileManager::writeVaultWithKey(const crypto::CachedVaultKey& key) const {
    QFileInfo fi(m_vaultPath);
    QDir().mkpath(fi.absolutePath());

    QByteArray json = serializeProfilesJson();
    auto encrypted = crypto::VaultCrypto::encryptWithCachedKey(json, key);
    crypto::secureWipe(json);
    if (!encrypted) {
        return std::unexpected(encrypted.error());
    }

    QSaveFile f(m_vaultPath);
    if (!f.open(QIODevice::WriteOnly)) {
        return std::unexpected(u"Cannot write vault '%1': %2"_s.arg(m_vaultPath, f.errorString()));
    }
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (f.write(*encrypted) != encrypted->size()) {
        f.cancelWriting();
        return std::unexpected(u"Failed to write vault '%1': %2"_s.arg(m_vaultPath, f.errorString()));
    }
    if (!f.commit()) {
        return std::unexpected(u"Failed to atomically commit vault '%1'"_s.arg(m_vaultPath));
    }
    return {};
}

std::expected<void, QString> ProfileManager::load(const QString& passphrase) {
    m_lastSaveError.clear();
    QFile f(m_vaultPath);
    if (!f.exists()) {
        wipeProfilesInMemory();
        m_cachedKey.clear();
        m_loadError.clear();
        m_transferStatsDirty = false;
        m_locked = false;
        m_keyMode = crypto::VaultKeyMode::MachineBound;
        emit profilesChanged();
        emit lockStateChanged(false);
        return {};
    }

    if (f.size() > kMaxVaultFileBytes) {
        m_loadError = u"Vault file '%1' exceeds 16 MiB safety limit"_s.arg(m_vaultPath);
        wipeProfilesInMemory();
        m_cachedKey.clear();
        m_locked = false;
        emit profilesChanged();
        emit lockStateChanged(false);
        return std::unexpected(m_loadError);
    }

    if (!f.open(QIODevice::ReadOnly)) {
        m_loadError = u"Unable to read vault '%1': %2"_s.arg(m_vaultPath, f.errorString());
        return std::unexpected(m_loadError);
    }

    const QByteArray raw = f.readAll();
    f.close();

    auto meta = crypto::VaultCrypto::inspectHeader(raw);
    if (!meta) {
        m_loadError = meta.error();
        wipeProfilesInMemory();
        m_cachedKey.clear();
        m_locked = false;
        emit profilesChanged();
        emit lockStateChanged(false);
        return std::unexpected(m_loadError);
    }
    m_keyMode = meta->keyMode;

    if (m_keyMode == crypto::VaultKeyMode::PassphraseArgon2 && passphrase.isEmpty()) {
        m_loadError.clear();
        m_locked = true;
        wipeProfilesInMemory();
        m_cachedKey.clear();
        emit lockStateChanged(true);
        emit profilesChanged();
        return {};
    }

    crypto::CachedVaultKey derivedKey;
    auto decrypted = crypto::VaultCrypto::decrypt(raw, passphrase, &derivedKey);
    if (!decrypted) {
        if (m_keyMode == crypto::VaultKeyMode::PassphraseArgon2) {
            m_loadError.clear();
            m_locked = true;
            m_cachedKey.clear();
            emit lockStateChanged(true);
        } else {
            m_loadError = decrypted.error();
            wipeProfilesInMemory();
            m_cachedKey.clear();
            m_locked = false;
            emit profilesChanged();
            emit lockStateChanged(false);
        }
        return std::unexpected(decrypted.error());
    }

    auto parsed = deserializeProfilesJson(*decrypted);
    crypto::secureWipe(*decrypted);
    if (!parsed) {
        m_loadError = parsed.error();
        wipeProfilesInMemory();
        m_cachedKey.clear();
        m_locked = false;
        emit profilesChanged();
        emit lockStateChanged(false);
        return std::unexpected(m_loadError);
    }

    wipeProfilesInMemory();
    m_profiles = std::move(*parsed);
    m_cachedKey = std::move(derivedKey);
    m_loadError.clear();
    m_lastSaveError.clear();
    m_transferStatsDirty = false;
    m_locked = false;
    log::info(u"Vault"_s, u"Loaded %1 encrypted tunnel profile(s)"_s.arg(m_profiles.size()));
    emit lockStateChanged(false);
    emit profilesChanged();
    return {};
}

std::expected<void, QString> ProfileManager::unlock(const QString& passphrase) {
    return load(passphrase);
}

bool ProfileManager::lock() {
    if (m_locked || !isPassphraseProtected() || !m_loadError.isEmpty()) {
        return false;
    }
    flushTransferStats();
    m_cachedKey.clear();
    wipeProfilesInMemory();
    m_locked = true;
    emit lockStateChanged(true);
    emit profilesChanged();
    return true;
}

std::expected<void, QString> ProfileManager::backupAndResetVault() {
    if (QFile::exists(m_vaultPath)) {
        const QString stamp = QDateTime::currentDateTimeUtc().toString(u"yyyyMMdd-HHmmss"_s);
        QString backupPath = u"%1.corrupt-%2.bak"_s.arg(m_vaultPath, stamp);
        int suffix = 1;
        while (QFile::exists(backupPath)) {
            backupPath = u"%1.corrupt-%2-%3.bak"_s.arg(m_vaultPath, stamp).arg(suffix++);
        }
        if (!QFile::rename(m_vaultPath, backupPath)) {
            return std::unexpected(u"Failed to back up unreadable vault to '%1'"_s.arg(backupPath));
        }
        log::warning(u"Vault"_s, u"Backed up unreadable vault to '%1' and reset"_s.arg(backupPath));
    }

    wipeProfilesInMemory();
    m_cachedKey.clear();
    m_loadError.clear();
    m_lastSaveError.clear();
    m_transferStatsDirty = false;
    m_locked = false;
    m_keyMode = crypto::VaultKeyMode::MachineBound;
    emit lockStateChanged(false);
    emit profilesChanged();
    return {};
}

std::expected<void, QString> ProfileManager::setMasterPassphrase(const QString& newPassphrase) {
    if (m_locked) {
        return std::unexpected(u"Unlock the vault before setting a master passphrase"_s);
    }
    if (!m_loadError.isEmpty()) {
        return std::unexpected(u"Resolve vault load error before modifying passphrase: %1"_s.arg(m_loadError));
    }
    if (newPassphrase.size() < 6) {
        return std::unexpected(u"Master passphrase must be at least 6 characters"_s);
    }

    auto newKey = crypto::VaultCrypto::deriveNewKey(
        crypto::VaultKeyMode::PassphraseArgon2, newPassphrase);
    if (!newKey) {
        return std::unexpected(newKey.error());
    }

    auto res = writeVaultWithKey(*newKey);
    if (!res) {
        m_lastSaveError = res.error();
        return res;
    }

    m_keyMode = crypto::VaultKeyMode::PassphraseArgon2;
    m_cachedKey = std::move(*newKey);
    m_lastSaveError.clear();
    m_transferStatsDirty = false;
    log::info(u"Vault"_s, u"Vault re-encrypted with Argon2id + XChaCha20-Poly1305 passphrase protection"_s);
    emit lockStateChanged(false);
    return {};
}

std::expected<void, QString> ProfileManager::clearMasterPassphrase() {
    if (m_locked) {
        return std::unexpected(u"Unlock the vault before clearing the master passphrase"_s);
    }
    if (!m_loadError.isEmpty()) {
        return std::unexpected(u"Resolve vault load error before modifying passphrase: %1"_s.arg(m_loadError));
    }

    auto newKey = crypto::VaultCrypto::deriveNewKey(crypto::VaultKeyMode::MachineBound);
    if (!newKey) {
        return std::unexpected(newKey.error());
    }

    auto res = writeVaultWithKey(*newKey);
    if (!res) {
        m_lastSaveError = res.error();
        return res;
    }

    m_keyMode = crypto::VaultKeyMode::MachineBound;
    m_cachedKey = std::move(*newKey);
    m_lastSaveError.clear();
    m_transferStatsDirty = false;
    log::info(u"Vault"_s, u"Vault switched to seamless machine-bound encryption"_s);
    emit lockStateChanged(false);
    return {};
}

std::expected<void, QString> ProfileManager::save() const {
    if (m_locked) {
        m_lastSaveError = u"Cannot save locked vault"_s;
        return std::unexpected(m_lastSaveError);
    }
    if (!m_loadError.isEmpty()) {
        m_lastSaveError = u"Refusing to overwrite unreadable vault: %1"_s.arg(m_loadError);
        return std::unexpected(m_lastSaveError);
    }

    if (!m_cachedKey.isValid()) {
        if (m_keyMode != crypto::VaultKeyMode::MachineBound) {
            m_lastSaveError = u"Vault encryption key is not initialized"_s;
            return std::unexpected(m_lastSaveError);
        }
        auto derived = crypto::VaultCrypto::deriveNewKey(crypto::VaultKeyMode::MachineBound);
        if (!derived) {
            m_lastSaveError = derived.error();
            return std::unexpected(m_lastSaveError);
        }
        m_cachedKey = std::move(*derived);
    }

    auto res = writeVaultWithKey(m_cachedKey);
    if (!res) {
        m_lastSaveError = res.error();
        return res;
    }
    m_lastSaveError.clear();
    m_transferStatsDirty = false;
    return {};
}

const TunnelProfile* ProfileManager::findPtrById(const QString& id) const {
    for (const auto& p : m_profiles) {
        if (p.id == id) {
            return &p;
        }
    }
    return nullptr;
}

std::optional<TunnelProfile> ProfileManager::findById(const QString& id) const {
    if (const TunnelProfile* p = findPtrById(id)) {
        return *p;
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
    if (m_locked || !m_loadError.isEmpty()) {
        m_lastSaveError = m_locked
            ? u"Cannot modify locked vault"_s
            : u"Cannot modify unreadable vault: %1"_s.arg(m_loadError);
        log::warning(u"Vault"_s, m_lastSaveError);
        return {};
    }

    TunnelProfile profile = TunnelProfile::createNew(cfg, group);
    m_profiles.append(profile);
    if (auto res = save(); !res) {
        wipeProfileSecrets(m_profiles.last());
        m_profiles.removeLast();
        m_lastSaveError = res.error();
        log::error(u"Vault"_s, u"Failed to save profile '%1': %2"_s.arg(profile.config.name, res.error()));
        return {};
    }
    log::info(u"Vault"_s, u"Added profile '%1' (%2)"_s.arg(
        profile.config.name, protocol::versionToTag(profile.config.detectVersion())));
    emit profilesChanged();
    return profile;
}

std::expected<void, QString> ProfileManager::updateProfile(const TunnelProfile& updated) {
    if (m_locked) {
        m_lastSaveError = u"Cannot modify locked vault"_s;
        return std::unexpected(m_lastSaveError);
    }
    if (!m_loadError.isEmpty()) {
        m_lastSaveError = u"Cannot modify unreadable vault: %1"_s.arg(m_loadError);
        return std::unexpected(m_lastSaveError);
    }
    for (auto& p : m_profiles) {
        if (p.id == updated.id) {
            TunnelProfile previous = std::move(p);
            p = updated;
            if (auto res = save(); !res) {
                wipeProfileSecrets(p);
                p = std::move(previous);
                m_lastSaveError = res.error();
                return res;
            }
            wipeProfileSecrets(previous);
            emit profilesChanged();
            return {};
        }
    }
    return std::unexpected(u"Profile not found: %1"_s.arg(updated.id));
}

bool ProfileManager::removeProfile(const QString& id) {
    if (m_locked || !m_loadError.isEmpty()) {
        m_lastSaveError = m_locked
            ? u"Cannot modify locked vault"_s
            : u"Cannot modify unreadable vault: %1"_s.arg(m_loadError);
        return false;
    }
    for (qsizetype i = 0; i < m_profiles.size(); ++i) {
        if (m_profiles[i].id == id) {
            TunnelProfile backup = std::move(m_profiles[i]);
            m_profiles.removeAt(i);
            if (auto res = save(); !res) {
                m_profiles.insert(i, std::move(backup));
                m_lastSaveError = res.error();
                log::error(u"Vault"_s, u"Failed to remove profile: %1"_s.arg(res.error()));
                return false;
            }
            const QString removedName = backup.config.name;
            wipeProfileSecrets(backup);
            log::info(u"Vault"_s, u"Removed profile '%1'"_s.arg(removedName));
            emit profilesChanged();
            return true;
        }
    }
    return false;
}

std::optional<TunnelProfile> ProfileManager::duplicateProfile(const QString& id) {
    if (m_locked || !m_loadError.isEmpty()) {
        m_lastSaveError = m_locked
            ? u"Cannot modify locked vault"_s
            : u"Cannot modify unreadable vault: %1"_s.arg(m_loadError);
        return std::nullopt;
    }
    const TunnelProfile* existing = findPtrById(id);
    if (!existing) {
        return std::nullopt;
    }
    protocol::TunnelConfig copy = existing->config;
    copy.name = existing->config.name + u" (Copy)"_s;
    const QString group = existing->group;
    TunnelProfile added = addProfile(copy, group);
    if (added.id.isEmpty()) {
        return std::nullopt;
    }
    return added;
}

bool ProfileManager::toggleFavorite(const QString& id) {
    if (m_locked || !m_loadError.isEmpty()) {
        m_lastSaveError = m_locked
            ? u"Cannot modify locked vault"_s
            : u"Cannot modify unreadable vault: %1"_s.arg(m_loadError);
        return false;
    }
    for (auto& p : m_profiles) {
        if (p.id == id) {
            const bool prev = p.favorite;
            p.favorite = !prev;
            if (auto res = save(); !res) {
                p.favorite = prev;
                m_lastSaveError = res.error();
                log::error(u"Vault"_s, u"Failed to save favorite flag: %1"_s.arg(res.error()));
                return false;
            }
            emit profilesChanged();
            return true;
        }
    }
    return false;
}

bool ProfileManager::toggleFailoverMember(const QString& id) {
    if (m_locked || !m_loadError.isEmpty()) {
        m_lastSaveError = m_locked
            ? u"Cannot modify locked vault"_s
            : u"Cannot modify unreadable vault: %1"_s.arg(m_loadError);
        return false;
    }
    for (auto& p : m_profiles) {
        if (p.id == id) {
            const bool prev = p.failoverMember;
            p.failoverMember = !prev;
            if (auto res = save(); !res) {
                p.failoverMember = prev;
                m_lastSaveError = res.error();
                log::error(u"Vault"_s, u"Failed to save failover flag: %1"_s.arg(res.error()));
                return false;
            }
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
            m_transferStatsDirty = true;
            emit profileTransferUpdated(id, p.totalRxBytes, p.totalTxBytes);
            return;
        }
    }
}

void ProfileManager::flushTransferStats() {
    if (!m_transferStatsDirty || m_locked || !m_loadError.isEmpty()) {
        return;
    }
    if (auto res = save(); !res) {
        log::warning(u"Vault"_s, u"Failed to persist transfer stats: %1"_s.arg(res.error()));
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
    if (m_locked) {
        return std::unexpected(u"Cannot export locked vault"_s);
    }
    if (!m_loadError.isEmpty()) {
        return std::unexpected(u"Cannot export unreadable vault: %1"_s.arg(m_loadError));
    }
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
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (f.write(*blob) != blob->size()) {
        f.cancelWriting();
        return std::unexpected(u"Failed to write backup file '%1'"_s.arg(filePath));
    }
    if (!f.commit()) {
        return std::unexpected(u"Failed to finalize backup file"_s);
    }
    return {};
}

std::expected<int, QString> ProfileManager::importEncryptedBackup(
    const QString& filePath,
    const QString& passphrase) {
    if (m_locked) {
        m_lastSaveError = u"Cannot import into locked vault"_s;
        return std::unexpected(m_lastSaveError);
    }
    if (!m_loadError.isEmpty()) {
        m_lastSaveError = u"Cannot import into unreadable vault: %1"_s.arg(m_loadError);
        return std::unexpected(m_lastSaveError);
    }

    QFile f(filePath);
    if (!f.exists()) {
        return std::unexpected(u"Backup file not found: '%1'"_s.arg(filePath));
    }
    if (f.size() > kMaxVaultFileBytes) {
        return std::unexpected(u"Backup file '%1' exceeds 16 MiB safety limit"_s.arg(filePath));
    }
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

    const qsizetype prevCount = m_profiles.size();
    int added = 0;
    for (const auto& item : *list) {
        if (!findPtrById(item.id)) {
            m_profiles.append(item);
            ++added;
        }
    }
    if (added > 0) {
        if (auto res = save(); !res) {
            while (m_profiles.size() > prevCount) {
                wipeProfileSecrets(m_profiles.last());
                m_profiles.removeLast();
            }
            m_lastSaveError = res.error();
            return std::unexpected(res.error());
        }
        emit profilesChanged();
    }
    return added;
}

} // namespace lethe::core
