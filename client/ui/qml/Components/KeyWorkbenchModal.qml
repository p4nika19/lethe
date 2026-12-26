import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "../Controls"

Popup {
    id: dialogPopup
    property bool open: false

    property string privKey: ""
    property string pubKey: ""
    property string fingerprint: "—"
    property bool keyValid: true
    property string symKey: ""

    anchors.centerIn: Overlay.overlay
    width: Math.min((Overlay.overlay ? Overlay.overlay.width : 1000) - 64, 560)
    height: Math.min((Overlay.overlay ? Overlay.overlay.height : 700) - 48, layout.implicitHeight + 40)
    padding: 20
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    function regenerateAll() {
        const kp = App.generateKeyPair()
        if (kp.ok) {
            privKey = kp.privateKey
            pubKey = kp.publicKey
            fingerprint = kp.fingerprint
            keyValid = true
        }
        symKey = App.generateRandomKey32()
    }

    onOpenChanged: {
        if (open) {
            if (privKey.length === 0) regenerateAll()
            if (!visible) visible = true
        } else if (visible) {
            close()
        }
    }

    onClosed: {
        if (open) open = false
    }

    Overlay.modal: Rectangle {
        color: LetheTheme.bgScrim
    }

    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 120 }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 90 }
    }

    background: Rectangle {
        radius: LetheTheme.radiusLg
        color: LetheTheme.bgSurface
        border.width: 1
        border.color: LetheTheme.borderStrong
    }

    contentItem: ColumnLayout {
        id: layout
        spacing: 14

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 2
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Cryptographic Key Workbench")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    color: LetheTheme.textPrimary
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("RFC 7748 Curve25519 clamped keypairs, PSK, and AWG 3.1 HeaderProtectionKey via libsodium.")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 12
                    color: LetheTheme.textSecondary
                    wrapMode: Text.WordWrap
                }
            }

            LetheButton {
                Layout.alignment: Qt.AlignTop
                compact: true
                variant: "ghost"
                iconName: "close"
                tooltipText: qsTr("Close (Esc)")
                onClicked: dialogPopup.open = false
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 5
            Text {
                Layout.fillWidth: true
                text: qsTr("PRIVATE KEY (X25519 · EDIT TO DERIVE PUBLIC KEY)")
                font.family: LetheTheme.fontMono
                font.pixelSize: 10
                font.letterSpacing: 0.7
                color: LetheTheme.textMuted
                elide: Text.ElideRight
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                LetheField {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    monospace: true
                    invalid: !dialogPopup.keyValid
                    text: dialogPopup.privKey
                    onTextEdited: {
                        dialogPopup.privKey = text
                        const d = App.derivePublicKey(text)
                        if (d.ok) {
                            dialogPopup.pubKey = d.publicKey
                            dialogPopup.fingerprint = d.fingerprint
                            dialogPopup.keyValid = true
                        } else {
                            dialogPopup.pubKey = ""
                            dialogPopup.fingerprint = ""
                            dialogPopup.keyValid = false
                        }
                    }
                }
                LetheButton {
                    compact: true
                    iconName: "copy"
                    text: qsTr("Copy")
                    enabled: dialogPopup.privKey.length > 0
                    onClicked: App.copySecretToClipboard(dialogPopup.privKey, qsTr("Private key copied"))
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 5
            RowLayout {
                Layout.fillWidth: true
                Text {
                    text: qsTr("DERIVED PUBLIC KEY")
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 10
                    font.letterSpacing: 0.7
                    color: LetheTheme.textMuted
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: dialogPopup.keyValid
                        ? qsTr("FP %1").arg(dialogPopup.fingerprint)
                        : qsTr("Invalid key")
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 10
                    color: dialogPopup.keyValid ? LetheTheme.signalOk : LetheTheme.signalErr
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                LetheField {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    monospace: true
                    readOnly: true
                    text: dialogPopup.pubKey
                }
                LetheButton {
                    compact: true
                    iconName: "copy"
                    text: qsTr("Copy")
                    enabled: dialogPopup.keyValid && dialogPopup.pubKey.length > 0
                    onClicked: App.copyToClipboard(dialogPopup.pubKey, qsTr("Public key copied"))
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 5
            Text {
                Layout.fillWidth: true
                text: qsTr("PRESHARED KEY / AWG 3.1 HEADER PROTECTION KEY (32B CSPRNG)")
                font.family: LetheTheme.fontMono
                font.pixelSize: 10
                font.letterSpacing: 0.7
                color: LetheTheme.textMuted
                elide: Text.ElideRight
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                LetheField {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    monospace: true
                    readOnly: true
                    text: dialogPopup.symKey
                }
                LetheButton {
                    compact: true
                    iconName: "copy"
                    text: qsTr("Copy")
                    enabled: dialogPopup.symKey.length > 0
                    onClicked: App.copySecretToClipboard(dialogPopup.symKey, qsTr("32-byte key copied"))
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            LetheButton {
                variant: "secondary"
                iconName: "refresh"
                text: qsTr("Regenerate Keys")
                onClicked: dialogPopup.regenerateAll()
            }
            Item { Layout.fillWidth: true }
            LetheButton {
                variant: "primary"
                text: qsTr("Done")
                onClicked: dialogPopup.open = false
            }
        }
    }
}
