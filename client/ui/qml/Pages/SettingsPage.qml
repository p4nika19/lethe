import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Theme
import "../Controls"

Item {
    id: page

    FileDialog {
        id: exportBackupDialog
        fileMode: FileDialog.SaveFile
        title: qsTr("Save Encrypted Vault Backup")
        nameFilters: [qsTr("Lethe Encrypted Vault (*.lthv)")]
        onAccepted: {
            if (backupPassField.text.length < 6) {
                App.showToast(qsTr("Enter a backup passphrase (min 6 chars) first"), true)
                return
            }
            App.exportVaultBackup(selectedFile, backupPassField.text)
        }
    }

    FileDialog {
        id: importBackupDialog
        title: qsTr("Restore Encrypted Vault Backup")
        nameFilters: [qsTr("Lethe Encrypted Vault (*.lthv)")]
        onAccepted: {
            if (backupPassField.text.length === 0) {
                App.showToast(qsTr("Enter the backup passphrase before restoring"), true)
                return
            }
            App.importVaultBackup(selectedFile, backupPassField.text)
        }
    }

    ScrollView {
        anchors.fill: parent
        anchors.margins: 22
        clip: true
        contentWidth: availableWidth

        ColumnLayout {
            width: Math.min(parent.width, 760)
            spacing: 16

            Column {
                spacing: 2
                Text {
                    text: qsTr("Preferences & Vault Security")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: LetheTheme.textPrimary
                }
                Text {
                    text: qsTr("Configure language, tunnel runtime behavior, desktop integration, and encrypted storage.")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 12
                    color: LetheTheme.textSecondary
                }
            }

            // Appearance & Language
            LethePanel {
                Layout.fillWidth: true
                implicitHeight: appCol.implicitHeight + 28

                ColumnLayout {
                    id: appCol
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 12

                    Text {
                        text: qsTr("APPEARANCE, LANGUAGE & UNITS")
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.0
                        color: LetheTheme.textMuted
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Interface Language"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Follow system locale or switch immediately without restart"); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheSegmented {
                            model: [qsTr("Auto"), "Русский", "English"]
                            currentIndex: App.languageIndex
                            onActivated: function(idx) { App.setLanguageByIndex(idx) }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: LetheTheme.borderSubtle }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Color Theme"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Graphite dark or warm stone paper light palette"); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheSegmented {
                            model: [qsTr("Dark"), qsTr("Light")]
                            currentIndex: App.darkMode ? 0 : 1
                            onActivated: function(idx) { App.theme = (idx === 0 ? "dark" : "light") }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: LetheTheme.borderSubtle }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Display Throughput in Bits/sec (Mbps)"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Switch between MiB/s and Mbps on telemetry meters"); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheToggle {
                            checked: App.useBitsPerSecond
                            onToggled: App.useBitsPerSecond = checked
                        }
                    }
                }
            }

            // Tunnel Runtime
            LethePanel {
                Layout.fillWidth: true
                implicitHeight: runCol.implicitHeight + 28

                ColumnLayout {
                    id: runCol
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 12

                    Text {
                        text: qsTr("TUNNEL ENGINE & RESILIENCE")
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.0
                        color: LetheTheme.textMuted
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("TUN Interface Name"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Linux network interface created by amneziawg-go (max 15 chars)"); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheField {
                            Layout.preferredWidth: 140
                            monospace: true
                            text: App.interfaceName
                            onEditingFinished: App.interfaceName = text
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: LetheTheme.borderSubtle }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Simulation / Dry-Run Backend"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Emulate UAPI handshakes and telemetry without root or amneziawg-go"); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheToggle {
                            checked: App.simulationMode
                            onToggled: App.simulationMode = checked
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: LetheTheme.borderSubtle }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Auto-Reconnect"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Exponential backoff retry if backend or handshake drops"); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheToggle {
                            checked: App.autoReconnect
                            onToggled: App.autoReconnect = checked
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Profile Failover"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Switch to next starred/failover tunnel after 3 failed retries"); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheToggle {
                            checked: App.failoverEnabled
                            onToggled: App.failoverEnabled = checked
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Handshake Staleness Watchdog"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Reconnect automatically if no handshake occurs for %1s").arg(App.handshakeStaleSec); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheToggle {
                            checked: App.handshakeWatchdog
                            onToggled: App.handshakeWatchdog = checked
                        }
                    }
                }
            }

            // Desktop Integration
            LethePanel {
                Layout.fillWidth: true
                implicitHeight: deskCol.implicitHeight + 28

                ColumnLayout {
                    id: deskCol
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 12

                    Text {
                        text: qsTr("DESKTOP INTEGRATION")
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.0
                        color: LetheTheme.textMuted
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Minimize to System Tray"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Keep running in tray when main window is closed"); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheToggle {
                            checked: App.minimizeToTray
                            onToggled: App.minimizeToTray = checked
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Launch at Login"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Install XDG autostart entry (~/.config/autostart/lethe.desktop)"); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheToggle {
                            checked: App.launchAtLogin
                            onToggled: App.launchAtLogin = checked
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text { text: qsTr("Auto-Connect Last Tunnel on Launch"); font.pixelSize: 13; color: LetheTheme.textPrimary }
                            Text { text: qsTr("Automatically establish the last active profile at startup"); font.pixelSize: 12; color: LetheTheme.textMuted }
                        }
                        LetheToggle {
                            checked: App.connectOnLaunch
                            onToggled: App.connectOnLaunch = checked
                        }
                    }
                }
            }

            // Encrypted Vault & Backups
            LethePanel {
                Layout.fillWidth: true
                implicitHeight: vaultCol.implicitHeight + 28

                ColumnLayout {
                    id: vaultCol
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 12

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: qsTr("ENCRYPTED VAULT (XCHACHA20-POLY1305)")
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.0
                            color: LetheTheme.textMuted
                        }
                        Item { Layout.fillWidth: true }
                        LetheBadge {
                            text: App.vaultPassphraseProtected ? qsTr("ARGON2ID PASSPHRASE") : qsTr("MACHINE-BOUND KEY")
                            tone: App.vaultPassphraseProtected ? "ok" : "neutral"
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        LetheField {
                            id: masterPassField
                            Layout.fillWidth: true
                            echoMode: TextInput.Password
                            placeholderText: qsTr("New master passphrase (min 6 chars)")
                        }
                        LetheButton {
                            variant: "secondary"
                            text: qsTr("Set Passphrase")
                            enabled: masterPassField.text.length >= 6
                            onClicked: {
                                var r = App.setVaultPassphrase(masterPassField.text)
                                if (r.ok) masterPassField.text = ""
                            }
                        }
                        LetheButton {
                            visible: App.vaultPassphraseProtected
                            variant: "ghost"
                            text: qsTr("Remove")
                            onClicked: App.clearVaultPassphrase()
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: LetheTheme.borderSubtle }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        LetheField {
                            id: backupPassField
                            Layout.fillWidth: true
                            echoMode: TextInput.Password
                            placeholderText: qsTr("Passphrase for portable encrypted backup (.lthv)")
                        }
                        LetheButton {
                            variant: "secondary"
                            iconName: "download"
                            text: qsTr("Export Backup")
                            onClicked: exportBackupDialog.open()
                        }
                        LetheButton {
                            variant: "secondary"
                            iconName: "upload"
                            text: qsTr("Restore")
                            onClicked: importBackupDialog.open()
                        }
                    }
                }
            }
        }
    }
}
