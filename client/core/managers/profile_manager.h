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

    static QString defaultVaultPath();

    void setVaultPath(const QString& path);
    QString vaultPath() const { return m_vaultPath; }

    bool isLocked() const { return m_locked; }
    bool isPassphraseProtected() const { return m_keyMode == crypto::VaultKeyMode::PassphraseArgon2; }

    std::expected<void, QString> load(const QString& passphrase = {});
    std::expected<void, QString> unlock(const QString& passphrase);
    std::expected<void, QString> setMasterPassphrase(const QString& newPassphrase);
    std::expected<void, QString> clearMasterPassphrase();
    std::expected<void, QString> save() const;

    const QList<TunnelProfile>& profiles() const { return m_profiles; }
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

    TunnelProfile createSampleLabProfile();

    std::expected<void, QString> exportEncryptedBackup(const QString& filePath, const QString& passphrase) const;
    std::expected<int, QString> importEncryptedBackup(const QString& filePath, const QString& passphrase);

signals:
    void profilesChanged();
    void profilePingChanged(const QString& id, int pingMs);
    void lockStateChanged(bool locked);

private:
    QByteArray serializeProfilesJson() const;
    std::expected<QList<TunnelProfile>, QString> deserializeProfilesJson(const QByteArray& bytes) const;

    QString m_vaultPath;
    QList<TunnelProfile> m_profiles;
    crypto::VaultKeyMode m_keyMode = crypto::VaultKeyMode::MachineBound;
    QString m_activePassphrase;
    bool m_locked = false;
};

} // namespace lethe::core
