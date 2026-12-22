import QtQuick
import QtQuick.Layouts
import Theme
import "../Controls"

Rectangle {
    id: overlay
    anchors.fill: parent
    visible: App.vaultLocked
    color: LetheTheme.bgCanvas
    z: 80

    property string errorMsg: ""

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
    }

    DropArea {
        anchors.fill: parent
    }

    Rectangle {
        width: 380
        implicitHeight: col.implicitHeight + 48
        anchors.centerIn: parent
        radius: LetheTheme.radiusLg
        color: LetheTheme.bgSurface
        border.width: 1
        border.color: LetheTheme.borderStrong

        ColumnLayout {
            id: col
            anchors.fill: parent
            anchors.margins: 24
            spacing: 14

            RowLayout {
                spacing: 10
                LetheIcon { name: "lock"; size: 18; color: LetheTheme.textPrimary }
                Text {
                    text: qsTr("Vault Locked")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: LetheTheme.textPrimary
                }
            }

            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Your Lethe tunnel vault is encrypted with Argon2id + XChaCha20-Poly1305. Enter your master passphrase to unlock.")
                font.family: LetheTheme.fontSans
                font.pixelSize: 13
                color: LetheTheme.textSecondary
            }

            LetheField {
                id: passField
                Layout.fillWidth: true
                echoMode: TextInput.Password
                placeholderText: qsTr("Master passphrase")
                onAccepted: unlockBtn.clicked()
            }

            Text {
                visible: overlay.errorMsg.length > 0
                text: overlay.errorMsg
                font.family: LetheTheme.fontSans
                font.pixelSize: 12
                color: LetheTheme.signalErr
            }

            LetheButton {
                id: unlockBtn
                Layout.fillWidth: true
                variant: "primary"
                text: qsTr("Unlock Vault")
                onClicked: {
                    var res = App.unlockVault(passField.text)
                    if (res.ok) {
                        passField.text = ""
                        overlay.errorMsg = ""
                    } else {
                        overlay.errorMsg = res.error || qsTr("Invalid passphrase")
                    }
                }
            }
        }
    }
}
