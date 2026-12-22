import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "Controls"
import "Components"
import "Pages"

ApplicationWindow {
    id: win
    visible: true
    width: 1140
    height: 740
    minimumWidth: 880
    minimumHeight: 600
    title: "Lethe — AmneziaWG"
    color: LetheTheme.bgCanvas

    property int currentPage: 0

    onClosing: function(close) {
        if (App.minimizeToTray && App.trayAvailable) {
            close.accepted = false
            win.hide()
        }
    }

    Binding {
        target: LetheTheme
        property: "dark"
        value: App.darkMode
    }

    // Keyboard shortcuts (disabled while vault is locked)
    Shortcut { sequence: "Ctrl+K"; enabled: !App.vaultLocked; onActivated: App.toggleConnection() }
    Shortcut { sequence: "Ctrl+I"; enabled: !App.vaultLocked; onActivated: importModal.open = true }
    Shortcut { sequence: "Ctrl+1"; enabled: !App.vaultLocked; onActivated: win.currentPage = 0 }
    Shortcut { sequence: "Ctrl+2"; enabled: !App.vaultLocked; onActivated: win.currentPage = 1 }
    Shortcut { sequence: "Ctrl+3"; enabled: !App.vaultLocked; onActivated: win.currentPage = 2 }
    Shortcut { sequence: "Ctrl+4"; enabled: !App.vaultLocked; onActivated: win.currentPage = 3 }
    Shortcut { sequence: "Ctrl+5"; enabled: !App.vaultLocked; onActivated: win.currentPage = 4 }
    Shortcut { sequence: "Ctrl+6"; enabled: !App.vaultLocked; onActivated: win.currentPage = 5 }
    Shortcut { sequence: "Ctrl+7"; enabled: !App.vaultLocked; onActivated: win.currentPage = 6 }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Sidebar {
            Layout.fillHeight: true
            currentPage: win.currentPage
            onPageSelected: function(idx) { win.currentPage = idx }
            onImportRequested: importModal.open = true
            onKeyWorkbenchRequested: keyModal.open = true
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: win.currentPage

            OverviewPage {
                onImportRequested: importModal.open = true
                onOpenTunnelsRequested: win.currentPage = 1
                onOpenSplitRequested: win.currentPage = 3
            }

            TunnelsPage {
                onImportRequested: importModal.open = true
                onExportRequested: function(pid) {
                    exportModal.profileId = pid
                    exportModal.open = true
                }
                onOpenObfuscationRequested: win.currentPage = 2
            }

            ObfuscationLabPage {}
            SplitTunnelPage {
                onPickProcessRequested: processPickerModal.open = true
            }
            DiagnosticsPage {}
            LogsPage {}
            SettingsPage {}
        }
    }

    // Drag & drop import anywhere on window
    DropArea {
        anchors.fill: parent
        enabled: !App.vaultLocked
        onDropped: function(drop) {
            if (drop.hasUrls && drop.urls.length > 0) {
                var res = App.importFromFileUrl(drop.urls[0])
                if (res.ok) {
                    win.currentPage = 1
                }
            } else if (drop.hasText) {
                var res2 = App.importFromText(drop.text)
                if (res2.ok) {
                    win.currentPage = 1
                }
            }
        }
    }

    ImportModal {
        id: importModal
        onImported: win.currentPage = 1
    }

    ExportQrModal {
        id: exportModal
    }

    KeyWorkbenchModal {
        id: keyModal
    }

    ProcessPickerModal {
        id: processPickerModal
        objectName: "processPickerModal"
    }

    VaultUnlockOverlay {}

    LetheToast {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 20
        z: 90
        message: App.toastMessage
        isError: App.toastIsError
    }
}
