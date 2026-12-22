import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Theme
import "../Controls"

Item {
    id: modal
    property bool open: false
    signal imported(string profileId)

    visible: open
    anchors.fill: parent
    z: 50

    Rectangle {
        anchors.fill: parent
        color: LetheTheme.bgScrim
        MouseArea {
            anchors.fill: parent
            onClicked: modal.open = false
        }
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Import AmneziaWG Config or QR Image")
        nameFilters: [
            qsTr("AmneziaWG / WireGuard / QR (*.conf *.txt *.vpn *.png *.jpg *.jpeg *.webp)"),
            qsTr("All files (*)")
        ]
        onAccepted: {
            var res = App.importFromFileUrl(selectedFile, groupField.text)
            if (res.ok) {
                modal.open = false
                modal.imported(res.id)
            }
        }
    }

    Rectangle {
        width: Math.min(parent.width - 64, 580)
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
                        text: qsTr("Import Tunnel Configuration")
                        font.family: LetheTheme.fontSans
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        color: LetheTheme.textPrimary
                    }
                    Text {
                        text: qsTr("Supports AmneziaWG 1.0–3.1 .conf, WireGuard .conf, vpn:// URIs, and QR code images.")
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

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                LetheButton {
                    Layout.fillWidth: true
                    variant: "secondary"
                    iconName: "upload"
                    text: qsTr("Open .conf / QR Image")
                    onClicked: fileDialog.open()
                }

                LetheButton {
                    Layout.fillWidth: true
                    variant: "secondary"
                    iconName: "copy"
                    text: qsTr("Paste Clipboard")
                    onClicked: {
                        var res = App.importFromClipboard()
                        if (res.ok) {
                            modal.open = false
                            modal.imported(res.id)
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Text {
                    text: qsTr("GROUP")
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 10
                    font.letterSpacing: 0.8
                    color: LetheTheme.textMuted
                }
                LetheField {
                    id: groupField
                    Layout.fillWidth: true
                    text: "Default"
                    placeholderText: qsTr("Group name (e.g. Personal, Work, Lab)")
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 170
                radius: LetheTheme.radiusSm
                color: LetheTheme.bgInput
                border.width: 1
                border.color: rawArea.activeFocus ? LetheTheme.borderFocus : LetheTheme.borderSubtle
                clip: true

                ScrollView {
                    anchors.fill: parent
                    anchors.margins: 4

                    TextArea {
                        id: rawArea
                        placeholderText: qsTr("Paste [Interface] ... [Peer] ... configuration or vpn://... link here")
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 12
                        color: LetheTheme.textPrimary
                        placeholderTextColor: LetheTheme.textMuted
                        wrapMode: TextArea.WrapAnywhere
                        background: null
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                LetheButton {
                    variant: "ghost"
                    text: qsTr("Create Blank")
                    onClicked: {
                        var id = App.createBlankProfile(qsTr("New AWG Tunnel"))
                        modal.open = false
                        modal.imported(id)
                    }
                }

                LetheButton {
                    variant: "ghost"
                    text: qsTr("Load AWG 3.1 Sample")
                    onClicked: {
                        var id = App.createSampleLabProfile()
                        modal.open = false
                        modal.imported(id)
                    }
                }

                Item { Layout.fillWidth: true }

                LetheButton {
                    variant: "secondary"
                    text: qsTr("Cancel")
                    onClicked: modal.open = false
                }

                LetheButton {
                    variant: "primary"
                    text: qsTr("Import")
                    enabled: rawArea.text.trim().length > 0
                    onClicked: {
                        var res = App.importFromText(rawArea.text, groupField.text)
                        if (res.ok) {
                            rawArea.text = ""
                            modal.open = false
                            modal.imported(res.id)
                        }
                    }
                }
            }
        }
    }
}
