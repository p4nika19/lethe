#pragma once

#include "client/ui/controllers/app_controller.h"

#include <QElapsedTimer>
#include <QMenu>
#include <QObject>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QWindow>

#include <memory>

namespace lethe {
namespace app {

class TrayController final : public QObject {
    Q_OBJECT

public:
    TrayController(ui::AppController* controller, QWindow* mainWindow, QObject* parent = nullptr);
    ~TrayController() override = default;

    bool isAvailable() const;
    static QIcon renderStatusIcon(int state);

signals:
    void availabilityChanged(bool available);

private slots:
    void tryInitTray();
    void onTelemetryChanged();
    void rebuildMenu();
    void updateIcon();
    void onActivated(QSystemTrayIcon::ActivationReason reason);
    void showAndRaiseWindow();
    void toggleWindowVisibility();

private:
    ui::AppController* m_controller = nullptr;
    QWindow* m_window = nullptr;
    std::unique_ptr<QSystemTrayIcon> m_tray;
    std::unique_ptr<QMenu> m_menu;
    QTimer m_initRetryTimer;
    int m_initAttempts = 0;

    // Cached state so 1-second telemetry ticks don't clear/rebuild DBusMenu or re-upload icons
    int m_lastIconState = -99;
    QString m_lastTooltip;
    int m_lastMenuState = -99;
    QString m_lastMenuProfileId;
    QString m_lastMenuProfileName;
    bool m_lastMenuConnected = false;
    bool m_lastMenuBusy = false;
    bool m_lastWindowVisible = true;
    QElapsedTimer m_lastToggleTimer;
};

} // namespace app
} // namespace lethe
