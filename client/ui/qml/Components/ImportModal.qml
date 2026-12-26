import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Theme
import "../Controls"

Popup {
    id: dialogPopup
    property bool open: false
    signal imported(string profileId)

    anchors.centerIn: Overlay.overlay
    width: Math.min((Overlay.overlay ? Overlay.overlay.width : 1000) - 64, 580)
    height: Math.min((Overlay.overlay ? Overlay.overlay.height : 700) - 48, layout.implicitHeight + 40)
    padding: 20
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    onOpenChanged: {
        if (open && !visible) {
            dialogPopup.visible = true
        } else if (!open && visible) {
            dialogPopup.close()
        }
    }

    onOpened: {
        if (!open) open = true
        rawArea.forceActiveFocus()
    }

    onClosed: {
        if (open) open = false
        rawArea.text = ""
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

    FileDialog {
        id: fileDialog
        title: qsTr("Import AmneziaWG Config or QR Image")
        nameFilters: [
            qsTr("AmneziaWG / WireGuard / QR (*.conf *.txt *.vpn *.png *.jpg *.jpeg *.webp)"),
            qsTr("All files (*)")
        ]
        onAccepted: {
            const res = App.importFromFileUrl(selectedFile, groupField.text)
            if (res.ok) {
                dialogPopup.open = false
                dialogPopup.imported(res.id)
            }
        }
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
                    text: qsTr("Import Tunnel Configuration")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    color: LetheTheme.textPrimary
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Supports AmneziaWG 1.0–3.1 .conf, WireGuard .conf, vpn:// URIs, and QR code images.")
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
                    const res = App.importFromClipboard(groupField.text)
                    if (res.ok) {
                        dialogPopup.open = false
                        dialogPopup.imported(res.id)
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
                text: qsTr("Default")
                placeholderText: qsTr("Group name (e.g. Personal, Work, Lab)")
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 130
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
                    const id = App.createBlankProfile(qsTr("New AWG Tunnel"))
                    if (id.length > 0) {
                        dialogPopup.open = false
                        dialogPopup.imported(id)
                    }
                }
            }

            LetheButton {
                variant: "ghost"
                text: qsTr("Load AWG 3.1 Sample")
                onClicked: {
                    const id = App.createSampleLabProfile()
                    if (id.length > 0) {
                        dialogPopup.open = false
                        dialogPopup.imported(id)
                    }
                }
            }

            Item { Layout.fillWidth: true }

            LetheButton {
                variant: "secondary"
                text: qsTr("Cancel")
                onClicked: dialogPopup.open = false
            }

            LetheButton {
                variant: "primary"
                text: qsTr("Import")
                enabled: rawArea.text.trim().length > 0
                onClicked: {
                    const res = App.importFromText(rawArea.text, groupField.text)
                    if (res.ok) {
                        rawArea.text = ""
                        dialogPopup.open = false
                        dialogPopup.imported(res.id)
                    }
                }
            }
        }
    }
}
