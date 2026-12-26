import QtQuick
import QtQuick.Layouts
import Theme
import "../Controls"

Rectangle {
    id: overlay
    anchors.fill: parent
    visible: App.vaultLocked || App.vaultLoadError.length > 0
    color: LetheTheme.bgCanvas
    z: 80

    property string errorMsg: ""

    onVisibleChanged: {
        if (visible && App.vaultLocked) {
            passField.forceActiveFocus()
        }
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        onWheel: function(w) { w.accepted = true }
    }

    DropArea {
        anchors.fill: parent
    }

    Rectangle {
        width: Math.min(parent.width - 48, 410)
        implicitHeight: col.implicitHeight + 48
        anchors.centerIn: parent
        radius: LetheTheme.radiusLg
        color: LetheTheme.bgSurface
        border.width: 1
        border.color: App.vaultLoadError.length > 0 ? LetheTheme.signalErrBorder : LetheTheme.borderStrong

        ColumnLayout {
            id: col
            anchors.fill: parent
            anchors.margins: 24
            spacing: 14

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                LetheIcon {
                    name: App.vaultLoadError.length > 0 ? "alert" : "lock"
                    size: 18
                    color: App.vaultLoadError.length > 0 ? LetheTheme.signalErr : LetheTheme.textPrimary
                }
                Text {
                    Layout.fillWidth: true
                    text: App.vaultLoadError.length > 0 ? qsTr("Vault Unreadable") : qsTr("Vault Locked")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: LetheTheme.textPrimary
                }
            }

            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: App.vaultLoadError.length > 0
                    ? qsTr("Existing vault.lthv could not be decrypted (%1). Lethe refused to overwrite it so your data is preserved. You can back it up to vault.lthv.bak and start a fresh vault.").arg(App.vaultLoadError)
                    : qsTr("Your Lethe tunnel vault is encrypted with Argon2id + XChaCha20-Poly1305. Enter your master passphrase to unlock.")
                font.family: LetheTheme.fontSans
                font.pixelSize: 13
                color: LetheTheme.textSecondary
            }

            LetheField {
                id: passField
                visible: App.vaultLocked && App.vaultLoadError.length === 0
                Layout.fillWidth: true
                passwordToggle: true
                placeholderText: qsTr("Master passphrase")
                onAccepted: unlockBtn.clicked()
            }

            Text {
                visible: overlay.errorMsg.length > 0
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: overlay.errorMsg
                font.family: LetheTheme.fontSans
                font.pixelSize: 12
                color: LetheTheme.signalErr
            }

            LetheButton {
                id: unlockBtn
                visible: App.vaultLocked && App.vaultLoadError.length === 0
                Layout.fillWidth: true
                variant: "primary"
                text: qsTr("Unlock Vault")
                onClicked: {
                    const res = App.unlockVault(passField.text, false)
                    if (res.ok) {
                        passField.text = ""
                        overlay.errorMsg = ""
                    } else {
                        overlay.errorMsg = res.error || qsTr("Invalid passphrase")
                    }
                }
            }

            LetheButton {
                visible: App.vaultLoadError.length > 0
                Layout.fillWidth: true
                variant: "danger"
                text: qsTr("Backup as vault.lthv.bak & Reset Vault")
                onClicked: {
                    const res = App.backupAndResetCorruptedVault()
                    if (!res.ok) {
                        overlay.errorMsg = res.error || qsTr("Failed to reset vault")
                    } else {
                        overlay.errorMsg = ""
                    }
                }
            }
        }
    }
}
