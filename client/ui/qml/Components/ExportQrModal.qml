import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Theme
import "../Controls"

Item {
    id: modal
    property bool open: false
    property string profileId: ""
    property bool asVpnUri: true

    visible: open
    anchors.fill: parent
    z: 50

    readonly property string payloadText: open && profileId.length > 0
        ? (asVpnUri ? App.exportVpnUri(profileId) : App.exportConfText(profileId))
        : ""
    readonly property string qrDataUrl: open && profileId.length > 0
        ? App.exportQrDataUrl(profileId, asVpnUri)
        : ""

    Rectangle {
        anchors.fill: parent
        color: LetheTheme.bgScrim
        MouseArea {
            anchors.fill: parent
            onClicked: modal.open = false
        }
    }

    FileDialog {
        id: saveConfDialog
        fileMode: FileDialog.SaveFile
        title: qsTr("Save AmneziaWG Configuration")
        nameFilters: [qsTr("WireGuard / AWG Config (*.conf)")]
        onAccepted: App.exportConfToFile(modal.profileId, selectedFile)
    }

    FileDialog {
        id: saveQrDialog
        fileMode: FileDialog.SaveFile
        title: qsTr("Save QR Code PNG")
        nameFilters: [qsTr("PNG Image (*.png)")]
        onAccepted: App.exportQrPngToFile(modal.profileId, modal.asVpnUri, selectedFile)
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
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Export & Share Tunnel")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    color: LetheTheme.textPrimary
                }
                LetheButton {
                    compact: true
                    implicitWidth: 30
                    variant: "ghost"
                    iconName: "close"
                    onClicked: modal.open = false
                }
            }

            LetheSegmented {
                model: [qsTr("vpn:// URI (Amnezia)"), qsTr("Native .conf")]
                currentIndex: modal.asVpnUri ? 0 : 1
                onActivated: function(idx) { modal.asVpnUri = (idx === 0) }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 16

                Rectangle {
                    Layout.preferredWidth: 196
                    Layout.preferredHeight: 196
                    radius: LetheTheme.radiusMd
                    color: "#FFFFFF"
                    border.width: 1
                    border.color: LetheTheme.borderStrong

                    Image {
                        anchors.fill: parent
                        anchors.margins: 8
                        source: modal.qrDataUrl
                        fillMode: Image.PreserveAspectFit
                        smooth: false
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 196
                    spacing: 8

                    Text {
                        text: modal.asVpnUri ? qsTr("AMNEZIA COMPATIBLE LINK") : qsTr("WIREGUARD / AWG CONFIG")
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 10
                        font.letterSpacing: 0.8
                        color: LetheTheme.textMuted
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: LetheTheme.radiusSm
                        color: LetheTheme.bgInput
                        border.width: 1
                        border.color: LetheTheme.borderSubtle
                        clip: true

                        ScrollView {
                            anchors.fill: parent
                            anchors.margins: 6
                            TextArea {
                                readOnly: true
                                text: modal.payloadText
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 11
                                color: LetheTheme.textSecondary
                                wrapMode: TextArea.WrapAnywhere
                                background: null
                            }
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                LetheButton {
                    variant: "secondary"
                    iconName: "download"
                    text: qsTr("Save .conf")
                    onClicked: saveConfDialog.open()
                }
                LetheButton {
                    variant: "secondary"
                    iconName: "qr"
                    text: qsTr("Save QR PNG")
                    onClicked: saveQrDialog.open()
                }

                Item { Layout.fillWidth: true }

                LetheButton {
                    variant: "primary"
                    iconName: "copy"
                    text: modal.asVpnUri ? qsTr("Copy vpn://") : qsTr("Copy .conf")
                    onClicked: App.copyToClipboard(modal.payloadText, modal.asVpnUri ? qsTr("Copied vpn:// link") : qsTr("Copied .conf"))
                }
            }
        }
    }
}
