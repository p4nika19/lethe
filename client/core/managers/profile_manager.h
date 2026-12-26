#pragma once

#include "client/core/models/profile.h"
#include "common/crypto/vault.h"

#include <QList>
#include <QObject>
#include <QString>

#include <expected>
#include <optional>

namespace lethe::core {

class ProfileManager final : public QObject {
    Q_OBJECT

public:
    explicit ProfileManager(QObject* parent = nullptr);
    ~ProfileManager() override;

    static QString defaultVaultPath();

    void setVaultPath(const QString& path);
    QString vaultPath() const { return m_vaultPath; }

    bool isLocked() const { return m_locked; }
    bool isPassphraseProtected() const { return m_keyMode == crypto::VaultKeyMode::PassphraseArgon2; }
    bool hasLoadError() const { return !m_loadError.isEmpty(); }
    QString loadError() const { return m_loadError; }
    QString lastSaveError() const { return m_lastSaveError; }

    std::expected<void, QString> load(const QString& passphrase = {});
    std::expected<void, QString> unlock(const QString& passphrase);
    bool lock();
    std::expected<void, QString> backupAndResetVault();
    std::expected<void, QString> setMasterPassphrase(const QString& newPassphrase);
    std::expected<void, QString> clearMasterPassphrase();
    std::expected<void, QString> save() const;

    const QList<TunnelProfile>& profiles() const { return m_profiles; }
    const TunnelProfile* findPtrById(const QString& id) const;
    std::optional<TunnelProfile> findById(const QString& id) const;
    std::optional<TunnelProfile> findByName(const QString& name) const;

    TunnelProfile addProfile(const protocol::TunnelConfig& cfg, const QString& group = QStringLiteral("Default"));
    std::expected<void, QString> updateProfile(const TunnelProfile& updated);
    bool removeProfile(const QString& id);
    std::optional<TunnelProfile> duplicateProfile(const QString& id);
    bool toggleFavorite(const QString& id);
    bool toggleFailoverMember(const QString& id);
    void updatePing(const QString& id, int pingMs);
    void recordTransfer(const QString& id, quint64 rxDelta, quint64 txDelta);
    void flushTransferStats();

    TunnelProfile createSampleLabProfile();

    std::expected<void, QString> exportEncryptedBackup(const QString& filePath, const QString& passphrase) const;
    std::expected<int, QString> importEncryptedBackup(const QString& filePath, const QString& passphrase);

signals:
    void profilesChanged();
    void profilePingChanged(const QString& id, int pingMs);
    void profileTransferUpdated(const QString& id, quint64 rx, quint64 tx);
    void lockStateChanged(bool locked);

private:
    static void wipeProfileSecrets(TunnelProfile& profile);
    void wipeProfilesInMemory();
    QByteArray serializeProfilesJson() const;
    std::expected<QList<TunnelProfile>, QString> deserializeProfilesJson(const QByteArray& bytes) const;
    std::expected<void, QString> writeVaultWithKey(const crypto::CachedVaultKey& key) const;

    static constexpr qint64 kMaxVaultFileBytes = 16LL * 1024 * 1024;

    QString m_vaultPath;
    QList<TunnelProfile> m_profiles;
    crypto::VaultKeyMode m_keyMode = crypto::VaultKeyMode::MachineBound;
    mutable crypto::CachedVaultKey m_cachedKey;
    bool m_locked = false;
    QString m_loadError;
    mutable QString m_lastSaveError;
    mutable bool m_transferStatsDirty = false;
};

} // namespace lethe::core
