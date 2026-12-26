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
            const res = App.exportVaultBackup(selectedFile, backupPassField.text)
            if (res.ok) {
                backupPassField.text = ""
            }
        }
    }

    FileDialog {
        id: importBackupDialog
        title: qsTr("Restore Encrypted Vault Backup")
        nameFilters: [qsTr("Lethe Encrypted Vault (*.lthv)")]
        onAccepted: {
            const res = App.importVaultBackup(selectedFile, backupPassField.text)
            if (res.ok) {
                backupPassField.text = ""
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: 14

        // Sticky page header (matches all other pages — never cuts cards mid-line on scroll)
        ColumnLayout {
            Layout.fillWidth: true
            Layout.maximumWidth: 820
            Layout.alignment: Qt.AlignHCenter
            spacing: 2

            Text {
                Layout.fillWidth: true
                text: qsTr("Preferences & Vault Security")
                font.family: LetheTheme.fontSans
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: LetheTheme.textPrimary
                elide: Text.ElideRight
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("Configure language, tunnel runtime behavior, desktop integration, and encrypted storage.")
                font.family: LetheTheme.fontSans
                font.pixelSize: 12
                color: LetheTheme.textSecondary
                wrapMode: Text.WordWrap
            }
        }

        ScrollView {
            id: settingsScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.vertical.policy: ScrollBar.AsNeeded

            Item {
                width: settingsScroll.availableWidth
                implicitHeight: settingsCol.implicitHeight + 8

                ColumnLayout {
                    id: settingsCol
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: Math.min(parent.width, 820)
                    spacing: 16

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
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("Interface Language"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Follow system locale or switch immediately without restart"); font.family: LetheTheme.fontSans; font.pixelSize: 12; color: LetheTheme.textMuted }
                                }
                                LetheSegmented {
                                    model: [qsTr("Auto"), "Русский", "English"]
                                    currentIndex: App.languageIndex
                                    onActivated: function(idx) { App.setLanguageByIndex(idx) }
                                }
                            }

                            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: LetheTheme.borderSubtle }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("Color Theme"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Graphite dark or warm stone paper light palette"); font.family: LetheTheme.fontSans; font.pixelSize: 12; color: LetheTheme.textMuted }
                                }
                                LetheSegmented {
                                    model: [qsTr("Dark"), qsTr("Light")]
                                    currentIndex: App.darkMode ? 0 : 1
                                    onActivated: function(idx) { App.theme = (idx === 0 ? "dark" : "light") }
                                }
                            }

                            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: LetheTheme.borderSubtle }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("Display Throughput in Bits/sec (Mbps)"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Switch between MiB/s and Mbps on telemetry meters"); font.family: LetheTheme.fontSans; font.pixelSize: 12; color: LetheTheme.textMuted }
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
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("TUN Interface Name"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Linux network interface created by amneziawg-go (max 15 chars)"); font.family: LetheTheme.fontSans; font.pixelSize: 12; color: LetheTheme.textMuted }
                                }
                                LetheField {
                                    Layout.preferredWidth: 140
                                    monospace: true
                                    maximumLength: 15
                                    validator: RegularExpressionValidator { regularExpression: /^[A-Za-z0-9_-]{1,15}$/ }
                                    text: App.interfaceName
                                    onEditingFinished: App.interfaceName = text
                                }
                            }

                            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: LetheTheme.borderSubtle }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("Simulation / Dry-Run Backend"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Emulate UAPI handshakes and telemetry without root or amneziawg-go"); font.family: LetheTheme.fontSans; font.pixelSize: 12; color: LetheTheme.textMuted }
                                }
                                LetheToggle {
                                    checked: App.simulationMode
                                    onToggled: App.simulationMode = checked
                                }
                            }

                            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: LetheTheme.borderSubtle }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("Auto-Reconnect"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Exponential backoff retry if backend or handshake drops"); font.family: LetheTheme.fontSans; font.pixelSize: 12; color: LetheTheme.textMuted }
                                }
                                LetheToggle {
                                    checked: App.autoReconnect
                                    onToggled: App.autoReconnect = checked
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("Profile Failover"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Switch to next starred/failover tunnel after 3 failed retries"); font.family: LetheTheme.fontSans; font.pixelSize: 12; color: LetheTheme.textMuted }
                                }
                                LetheToggle {
                                    checked: App.failoverEnabled
                                    onToggled: App.failoverEnabled = checked
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("Handshake Staleness Watchdog"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Reconnect automatically if no handshake occurs for %1s").arg(App.handshakeStaleSec); font.family: LetheTheme.fontSans; font.pixelSize: 12; color: LetheTheme.textMuted }
                                }
                                LetheField {
                                    Layout.preferredWidth: 74
                                    monospace: true
                                    enabled: App.handshakeWatchdog
                                    validator: IntValidator { bottom: 60; top: 900 }
                                    text: String(App.handshakeStaleSec)
                                    onEditingFinished: {
                                        const v = parseInt(text)
                                        if (!isNaN(v)) App.handshakeStaleSec = v
                                        text = String(App.handshakeStaleSec)
                                    }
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
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("Minimize to System Tray"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text {
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        text: App.trayAvailable
                                            ? qsTr("Keep running in tray when main window is closed")
                                            : qsTr("Keep running in tray when main window is closed (system tray not detected)")
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 12
                                        color: LetheTheme.textMuted
                                    }
                                }
                                LetheToggle {
                                    checked: App.minimizeToTray
                                    onToggled: App.minimizeToTray = checked
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("Launch at Login"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Install XDG autostart entry (~/.config/autostart/lethe.desktop)"); font.family: LetheTheme.fontSans; font.pixelSize: 12; color: LetheTheme.textMuted }
                                }
                                LetheToggle {
                                    checked: App.launchAtLogin
                                    onToggled: App.launchAtLogin = checked
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text { Layout.fillWidth: true; text: qsTr("Auto-Connect Last Tunnel on Launch"); font.family: LetheTheme.fontSans; font.pixelSize: 13; color: LetheTheme.textPrimary }
                                    Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Automatically establish the last active profile at startup"); font.family: LetheTheme.fontSans; font.pixelSize: 12; color: LetheTheme.textMuted }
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
                                spacing: 8
                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("ENCRYPTED VAULT (XCHACHA20-POLY1305)")
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    font.letterSpacing: 1.0
                                    color: LetheTheme.textMuted
                                    elide: Text.ElideRight
                                }
                                LetheBadge {
                                    text: App.vaultPassphraseProtected ? qsTr("ARGON2ID PASSPHRASE") : qsTr("MACHINE-BOUND KEY")
                                    tone: App.vaultPassphraseProtected ? "ok" : "neutral"
                                }
                            }

                            Text {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: App.vaultPassphraseProtected
                                    ? qsTr("Protected with Argon2id key derivation and XChaCha20-Poly1305 AEAD. Derived key is held in mlock memory until locked.")
                                    : qsTr("Currently uses a machine-bound local key (convenient auto-unlock on this host). Set a master passphrase for full local-at-rest protection.")
                                font.family: LetheTheme.fontSans
                                font.pixelSize: 11
                                color: LetheTheme.textSecondary
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                LetheField {
                                    id: masterPassField
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    passwordToggle: true
                                    placeholderText: qsTr("New master passphrase (min 6 chars)")
                                    onAccepted: setPassBtn.clicked()
                                }
                                LetheButton {
                                    id: setPassBtn
                                    variant: "secondary"
                                    text: qsTr("Set Passphrase")
                                    enabled: masterPassField.text.length >= 6
                                    onClicked: {
                                        const r = App.setVaultPassphrase(masterPassField.text)
                                        if (r.ok) masterPassField.text = ""
                                    }
                                }
                                LetheButton {
                                    visible: App.vaultPassphraseProtected
                                    variant: "secondary"
                                    iconName: "lock"
                                    text: qsTr("Lock")
                                    onClicked: App.lockVault()
                                }
                                LetheButton {
                                    visible: App.vaultPassphraseProtected
                                    variant: "ghost"
                                    text: qsTr("Remove")
                                    onClicked: App.clearVaultPassphrase()
                                }
                            }

                            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: LetheTheme.borderSubtle }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                LetheField {
                                    id: backupPassField
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    passwordToggle: true
                                    placeholderText: qsTr("Passphrase for portable encrypted backup (.lthv, min 6 chars)")
                                }
                                LetheButton {
                                    variant: "secondary"
                                    iconName: "download"
                                    text: qsTr("Export Backup")
                                    enabled: backupPassField.text.length >= 6
                                    onClicked: exportBackupDialog.open()
                                }
                                LetheButton {
                                    variant: "secondary"
                                    iconName: "upload"
                                    text: qsTr("Restore")
                                    enabled: backupPassField.text.length > 0
                                    onClicked: importBackupDialog.open()
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
