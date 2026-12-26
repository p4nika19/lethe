#include "client/app/tray_controller.h"

#include "common/ipc/ipc_protocol.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QtAlgorithms>

namespace lethe {
namespace app {

using namespace Qt::StringLiterals;

TrayController::TrayController(ui::AppController* controller, QWindow* mainWindow, QObject* parent)
    : QObject(parent), m_controller(controller), m_window(mainWindow) {
    m_initRetryTimer.setInterval(2000);
    connect(&m_initRetryTimer, &QTimer::timeout, this, &TrayController::tryInitTray);

    if (m_window) {
        m_lastWindowVisible = m_window->isVisible();
        connect(m_window, &QWindow::visibleChanged, this, [this](bool visible) {
            if (m_lastWindowVisible != visible) {
                m_lastWindowVisible = visible;
                rebuildMenu();
            }
        });
    }

    tryInitTray();
    if (!m_tray) {
        // On Wayland/Hyprland, Waybar/StatusNotifierWatcher may initialize slightly after autostart apps
        m_initRetryTimer.start();
    }
}

TrayController::~TrayController() {
    m_initRetryTimer.stop();
    if (m_tray) {
        m_tray->hide();
        m_tray->setContextMenu(nullptr);
    }
    m_tray.reset();
    if (m_menu) {
        qDeleteAll(m_menu->findChildren<QMenu*>(Qt::FindDirectChildrenOnly));
        m_menu->clear();
    }
    m_menu.reset();
}

void TrayController::tryInitTray() {
    if (m_tray || !m_controller) {
        m_initRetryTimer.stop();
        return;
    }

    ++m_initAttempts;
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        if (m_initAttempts >= 15) {
            m_initRetryTimer.stop();
        }
        return;
    }

    m_initRetryTimer.stop();
    m_menu = std::make_unique<QMenu>();
    m_tray = std::make_unique<QSystemTrayIcon>();
    m_tray->setContextMenu(m_menu.get());
    m_tray->setToolTip(u"Lethe — AmneziaWG"_s);

    connect(m_tray.get(), &QSystemTrayIcon::activated, this, &TrayController::onActivated);
    connect(m_controller, &ui::AppController::telemetryChanged, this, &TrayController::onTelemetryChanged);
    connect(m_controller, &ui::AppController::vaultStateChanged, this, &TrayController::rebuildMenu);
    connect(m_controller, &ui::AppController::languageChanged, this, [this] {
        m_lastIconState = -99;
        m_lastTooltip.clear();
        m_lastMenuState = -99;
        updateIcon();
        rebuildMenu();
    });
    connect(m_controller->profileManager(), &core::ProfileManager::profilesChanged,
            this, &TrayController::rebuildMenu);

    updateIcon();
    rebuildMenu();
    m_tray->show();

    m_controller->setTrayAvailable(true);
    emit availabilityChanged(true);
}

bool TrayController::isAvailable() const {
    return m_tray != nullptr;
}

QIcon TrayController::renderStatusIcon(int state) {
    QPixmap pm(64, 64);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    QColor ringColor(0xD8, 0xDA, 0xDF);
    QColor dotColor(0x6C, 0x70, 0x7A);

    switch (static_cast<ipc::TunnelState>(state)) {
    case ipc::TunnelState::Connected:
        ringColor = QColor(0x2E, 0x9E, 0x6E);
        dotColor = QColor(0x36, 0xBA, 0x82);
        break;
    case ipc::TunnelState::Connecting:
    case ipc::TunnelState::Handshaking:
    case ipc::TunnelState::Reconnecting:
        ringColor = QColor(0xC9, 0x8A, 0x2E);
        dotColor = QColor(0xDC, 0x9B, 0x3A);
        break;
    case ipc::TunnelState::Error:
        ringColor = QColor(0xCC, 0x4B, 0x4B);
        dotColor = QColor(0xDF, 0x5B, 0x5B);
        break;
    default:
        break;
    }

    p.setPen(QPen(ringColor, 4.0));
    p.setBrush(QColor(0x16, 0x17, 0x1A));
    p.drawRoundedRect(QRectF(4.0, 4.0, 56.0, 56.0), 13.0, 13.0);

    // Unified Lethe "L" mark matching deploy/linux/lethe.svg (128x128 scaled 0.5x to 64x64)
    QPainterPath lMark;
    lMark.moveTo(20.0, 17.0);
    lMark.lineTo(20.0, 46.0);
    lMark.lineTo(44.0, 46.0);
    QPen lPen(QColor(0xEA, 0xEC, 0xEF), 5.5, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
    p.setPen(lPen);
    p.setBrush(Qt::NoBrush);
    p.drawPath(lMark);

    p.setPen(Qt::NoPen);
    p.setBrush(dotColor);
    p.drawEllipse(QPointF(42.0, 23.0), 5.5, 5.5);

    return QIcon(pm);
}

void TrayController::onTelemetryChanged() {
    if (!m_tray || !m_controller) {
        return;
    }

    updateIcon();

    // Only rebuild DBusMenu when meaningful connection/profile state changed — NEVER on 1s rx/tx ticks,
    // otherwise Waybar/StatusNotifierHost drops or closes the open tray menu every second!
    const int st = m_controller->connectionState();
    const bool conn = m_controller->isConnected();
    const bool busy = m_controller->isBusy();
    const bool locked = m_controller->vaultLocked();
    const QString activeId = m_controller->activeProfileId();
    const QString activeName = m_controller->activeProfileName();

    if (st != m_lastMenuState || conn != m_lastMenuConnected || busy != m_lastMenuBusy
        || locked != m_lastMenuVaultLocked
        || activeId != m_lastMenuProfileId || activeName != m_lastMenuProfileName) {
        rebuildMenu();
    }
}

void TrayController::updateIcon() {
    if (!m_tray || !m_controller) {
        return;
    }
    const int st = m_controller->connectionState();
    if (st != m_lastIconState) {
        m_lastIconState = st;
        m_tray->setIcon(renderStatusIcon(st));
    }
    const QString tip = m_controller->isConnected()
        ? tr("Lethe · Connected (%1)").arg(m_controller->activeProfileName())
        : tr("Lethe · %1").arg(m_controller->connectionStateText());
    if (tip != m_lastTooltip) {
        m_lastTooltip = tip;
        m_tray->setToolTip(tip);
    }
}

void TrayController::rebuildMenu() {
    if (!m_menu || !m_controller) {
        return;
    }

    m_lastMenuState = m_controller->connectionState();
    m_lastMenuConnected = m_controller->isConnected();
    m_lastMenuBusy = m_controller->isBusy();
    m_lastMenuVaultLocked = m_controller->vaultLocked();
    m_lastMenuProfileId = m_controller->activeProfileId();
    m_lastMenuProfileName = m_controller->activeProfileName();

    qDeleteAll(m_menu->findChildren<QMenu*>(Qt::FindDirectChildrenOnly));
    m_menu->clear();

    QAction* statusAct = m_menu->addAction(
        m_lastMenuConnected
            ? tr("Connected: %1").arg(m_lastMenuProfileName)
            : tr("Status: %1").arg(m_controller->connectionStateText()));
    statusAct->setEnabled(false);

    m_menu->addSeparator();

    if (m_lastMenuVaultLocked) {
        QAction* unlockAct = m_menu->addAction(tr("Unlock Vault"));
        connect(unlockAct, &QAction::triggered, this, &TrayController::showAndRaiseWindow);
    } else {
        QAction* toggleAct = m_menu->addAction(
            m_lastMenuConnected || m_lastMenuBusy ? tr("Disconnect") : tr("Connect"));
        connect(toggleAct, &QAction::triggered, m_controller, &ui::AppController::toggleConnection);
    }

    const auto& profiles = m_controller->profileManager()->profiles();
    if (!m_lastMenuVaultLocked && !profiles.isEmpty()) {
        QMenu* sub = m_menu->addMenu(tr("Switch Tunnel"));
        for (const auto& p : profiles) {
            QAction* act = sub->addAction(u"%1  [%2]"_s.arg(
                p.config.name, protocol::versionToTag(p.config.detectVersion())));
            act->setCheckable(true);
            act->setChecked(p.id == m_lastMenuProfileId && m_lastMenuConnected);
            const QString id = p.id;
            connect(act, &QAction::triggered, this, [this, id] {
                m_controller->connectProfile(id);
            });
        }
    }

    m_menu->addSeparator();

    const bool winVisible = m_window && m_window->isVisible();
    QAction* showAct = m_menu->addAction(winVisible ? tr("Hide Lethe") : tr("Show Lethe"));
    connect(showAct, &QAction::triggered, this, [this] {
        if (m_window && m_window->isVisible()) {
            m_window->hide();
        } else {
            showAndRaiseWindow();
        }
    });

    QAction* quitAct = m_menu->addAction(tr("Quit"));
    connect(quitAct, &QAction::triggered, qApp, &QApplication::quit);
}

void TrayController::showAndRaiseWindow() {
    if (!m_window) {
        return;
    }
    if (m_window->windowStates() & Qt::WindowMinimized) {
        m_window->showNormal();
    } else {
        m_window->show();
    }
    m_window->raise();
    m_window->requestActivate();
}

void TrayController::toggleWindowVisibility() {
    if (!m_window) {
        return;
    }
    if (m_lastToggleTimer.isValid() && m_lastToggleTimer.elapsed() < 250) {
        return;
    }
    m_lastToggleTimer.start();

    if (m_window->isVisible() && !(m_window->windowStates() & Qt::WindowMinimized)) {
        m_window->hide();
    } else {
        showAndRaiseWindow();
    }
}

void TrayController::onActivated(QSystemTrayIcon::ActivationReason reason) {
    if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
        toggleWindowVisibility();
    } else if (reason == QSystemTrayIcon::MiddleClick && m_controller) {
        if (m_controller->vaultLocked()) {
            showAndRaiseWindow();
        } else {
            m_controller->toggleConnection();
        }
    }
}

} // namespace app
} // namespace lethe
