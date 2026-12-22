import QtQuick
import QtQuick.Layouts
import Theme
import "../Controls"

Item {
    id: modal
    property bool open: false

    visible: open
    anchors.fill: parent
    z: 50

    property string privKey: ""
    property string pubKey: ""
    property string fingerprint: "—"
    property string symKey: ""

    function regenerateAll() {
        var kp = App.generateKeyPair()
        if (kp.ok) {
            privKey = kp.privateKey
            pubKey = kp.publicKey
            fingerprint = kp.fingerprint
        }
        symKey = App.generateRandomKey32()
    }

    onOpenChanged: {
        if (open && privKey.length === 0) {
            regenerateAll()
        }
    }

    Rectangle {
        anchors.fill: parent
        color: LetheTheme.bgScrim
        MouseArea {
            anchors.fill: parent
            onClicked: modal.open = false
        }
    }

    Rectangle {
        width: Math.min(parent.width - 64, 540)
        implicitHeight: layout.implicitHeight + 36
        anchors.centerIn: parent
        radius: LetheTheme.radiusLg
        color: LetheTheme.bgSurface
        border.width: 1
        border.color: LetheTheme.borderStrong

        MouseArea {
            anchors.fill: parent
        }

        ColumnLayout {
            id: layout
            anchors.fill: parent
            anchors.margins: 20
            spacing: 14

            RowLayout {
                Layout.fillWidth: true
                Column {
                    Layout.fillWidth: true
                    spacing: 2
                    Text {
                        text: qsTr("Cryptographic Key Workbench")
                        font.family: LetheTheme.fontSans
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        color: LetheTheme.textPrimary
                    }
                    Text {
                        text: qsTr("RFC 7748 Curve25519 clamped keypairs, PSK, and AWG 3.1 HeaderProtectionKey via libsodium.")
                        font.family: LetheTheme.fontSans
                        font.pixelSize: 12
                        color: LetheTheme.textSecondary
                    }
                }
                LetheButton {
                    compact: true
                    implicitWidth: 30
                    variant: "ghost"
                    iconName: "close"
                    onClicked: modal.open = false
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5
                Text {
                    text: qsTr("PRIVATE KEY (X25519 · EDIT TO DERIVE PUBLIC KEY)")
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 10
                    font.letterSpacing: 0.7
                    color: LetheTheme.textMuted
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    LetheField {
                        Layout.fillWidth: true
                        monospace: true
                        text: modal.privKey
                        onTextEdited: {
                            modal.privKey = text
                            var d = App.derivePublicKey(text)
                            if (d.ok) {
                                modal.pubKey = d.publicKey
                                modal.fingerprint = d.fingerprint
                            } else {
                                modal.pubKey = ""
                                modal.fingerprint = qsTr("Invalid key")
                            }
                        }
                    }
                    LetheButton {
                        compact: true
                        iconName: "copy"
                        text: qsTr("Copy")
                        onClicked: App.copyToClipboard(modal.privKey, qsTr("Private key copied"))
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
                        text: "FP " + modal.fingerprint
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 10
                        color: LetheTheme.signalOk
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    LetheField {
                        Layout.fillWidth: true
                        monospace: true
                        readOnly: true
                        text: modal.pubKey
                    }
                    LetheButton {
                        compact: true
                        iconName: "copy"
                        text: qsTr("Copy")
                        onClicked: App.copyToClipboard(modal.pubKey, qsTr("Public key copied"))
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5
                Text {
                    text: qsTr("PRESHARED KEY / AWG 3.1 HEADER PROTECTION KEY (32B CSPRNG)")
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 10
                    font.letterSpacing: 0.7
                    color: LetheTheme.textMuted
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    LetheField {
                        Layout.fillWidth: true
                        monospace: true
                        readOnly: true
                        text: modal.symKey
                    }
                    LetheButton {
                        compact: true
                        iconName: "copy"
                        text: qsTr("Copy")
                        onClicked: App.copyToClipboard(modal.symKey, qsTr("32-byte key copied"))
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                LetheButton {
                    variant: "secondary"
                    iconName: "refresh"
                    text: qsTr("Regenerate Keys")
                    onClicked: modal.regenerateAll()
                }
                Item { Layout.fillWidth: true }
                LetheButton {
                    variant: "primary"
                    text: qsTr("Done")
                    onClicked: modal.open = false
                }
            }
        }
    }
}
