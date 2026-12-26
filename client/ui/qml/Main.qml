import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "Controls"
import "Components"
import "Pages"

ApplicationWindow {
    id: win
    visible: (typeof StartMinimized === "undefined") ? true : !StartMinimized
    width: 1140
    height: 740
    minimumWidth: 920
    minimumHeight: 620
    title: "Lethe — AmneziaWG"
    color: LetheTheme.bgCanvas

    property int currentPage: 0
    readonly property bool vaultOverlayVisible: App.vaultLocked || App.vaultLoadError.length > 0
    readonly property bool anyModalOpen: importModal.open || exportModal.open
        || keyModal.open || processPickerModal.open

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

    Binding {
        target: LetheTheme
        property: "fontSans"
        value: App.uiFontFamily
    }

    // Keyboard shortcuts (disabled while vault overlay or any modal is open)
    Shortcut { sequence: "Ctrl+K"; enabled: !win.vaultOverlayVisible && !win.anyModalOpen; onActivated: App.toggleConnection() }
    Shortcut { sequence: "Ctrl+I"; enabled: !win.vaultOverlayVisible && !win.anyModalOpen; onActivated: importModal.open = true }
    Shortcut { sequence: "Ctrl+1"; enabled: !win.vaultOverlayVisible && !win.anyModalOpen; onActivated: win.currentPage = 0 }
    Shortcut { sequence: "Ctrl+2"; enabled: !win.vaultOverlayVisible && !win.anyModalOpen; onActivated: win.currentPage = 1 }
    Shortcut { sequence: "Ctrl+3"; enabled: !win.vaultOverlayVisible && !win.anyModalOpen; onActivated: win.currentPage = 2 }
    Shortcut { sequence: "Ctrl+4"; enabled: !win.vaultOverlayVisible && !win.anyModalOpen; onActivated: win.currentPage = 3 }
    Shortcut { sequence: "Ctrl+5"; enabled: !win.vaultOverlayVisible && !win.anyModalOpen; onActivated: win.currentPage = 4 }
    Shortcut { sequence: "Ctrl+6"; enabled: !win.vaultOverlayVisible && !win.anyModalOpen; onActivated: win.currentPage = 5 }
    Shortcut { sequence: "Ctrl+7"; enabled: !win.vaultOverlayVisible && !win.anyModalOpen; onActivated: win.currentPage = 6 }

    RowLayout {
        anchors.fill: parent
        spacing: 0
        enabled: !win.vaultOverlayVisible && !win.anyModalOpen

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
            Layout.minimumWidth: 0
            currentIndex: win.currentPage

            OverviewPage {
                onImportRequested: importModal.open = true
                onOpenTunnelsRequested: win.currentPage = 1
                onOpenSplitRequested: win.currentPage = 3
                onOpenLogsRequested: win.currentPage = 5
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
        id: dropArea
        anchors.fill: parent
        enabled: !win.vaultOverlayVisible && !win.anyModalOpen
        onDropped: function(drop) {
            if (drop.hasUrls && drop.urls.length > 0) {
                const res = App.importFromFileUrl(drop.urls[0])
                if (res.ok) {
                    win.currentPage = 1
                }
            } else if (drop.hasText) {
                const res2 = App.importFromText(drop.text)
                if (res2.ok) {
                    win.currentPage = 1
                }
            }
        }
    }

    // Visual drag-and-drop discoverability overlay
    Rectangle {
        visible: dropArea.containsDrag
        anchors.fill: parent
        color: LetheTheme.bgScrim
        z: 45

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(parent.width - 80, 420)
            height: 140
            radius: LetheTheme.radiusLg
            color: LetheTheme.bgSurface
            border.width: 2
            border.color: LetheTheme.signalOk

            ColumnLayout {
                anchors.centerIn: parent
                spacing: 8
                LetheIcon {
                    Layout.alignment: Qt.AlignHCenter
                    name: "upload"
                    size: 24
                    color: LetheTheme.signalOk
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Drop .conf, vpn://, or QR image to import")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 14
                    font.weight: Font.Medium
                    color: LetheTheme.textPrimary
                }
            }
        }
    }

    ImportModal {
        id: importModal
        objectName: "importModal"
        onImported: win.currentPage = 1
    }

    ExportQrModal {
        id: exportModal
        objectName: "exportQrModal"
    }

    KeyWorkbenchModal {
        id: keyModal
        objectName: "keyWorkbenchModal"
    }

    ProcessPickerModal {
        id: processPickerModal
        objectName: "processPickerModal"
    }

    VaultUnlockOverlay {
        objectName: "vaultUnlockOverlay"
    }

    LetheToast {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 20
        z: 90
        message: App.toastMessage
        isError: App.toastIsError
        onDismissed: App.dismissToast()
    }
}
