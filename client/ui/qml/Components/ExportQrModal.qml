import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Theme
import "../Controls"

Popup {
    id: dialogPopup
    property bool open: false
    property string profileId: ""
    property bool asVpnUri: true
    property int qrPageIndex: 0
    property var exportData: ({ ok: false, payload: "", qrDataUrl: "", qrPages: [], error: "" })

    anchors.centerIn: Overlay.overlay
    width: Math.min((Overlay.overlay ? Overlay.overlay.width : 1000) - 64, 560)
    height: Math.min((Overlay.overlay ? Overlay.overlay.height : 700) - 48, layout.implicitHeight + 40)
    padding: 20
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    function refreshExport() {
        qrPageIndex = 0
        if (open && profileId.length > 0) {
            exportData = App.exportQrPayload(profileId, asVpnUri)
        } else {
            exportData = ({ ok: false, payload: "", qrDataUrl: "", qrPages: [], error: "" })
        }
    }

    onOpenChanged: {
        if (open) {
            refreshExport()
            if (!visible) visible = true
        } else if (visible) {
            close()
        }
    }
    onProfileIdChanged: if (open) refreshExport()
    onAsVpnUriChanged: if (open) refreshExport()
    onClosed: {
        if (open) open = false
    }

    readonly property var qrPages: exportData.qrPages || []
    readonly property string currentQrUrl: (qrPages.length > 0 && qrPageIndex < qrPages.length)
        ? qrPages[qrPageIndex]
        : (exportData.qrDataUrl || "")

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
        id: saveConfDialog
        fileMode: FileDialog.SaveFile
        title: qsTr("Save AmneziaWG Configuration")
        nameFilters: [qsTr("WireGuard / AWG Config (*.conf)")]
        onAccepted: App.exportConfToFile(dialogPopup.profileId, selectedFile)
    }

    FileDialog {
        id: saveQrDialog
        fileMode: FileDialog.SaveFile
        title: qsTr("Save QR Code PNG")
        nameFilters: [qsTr("PNG Image (*.png)")]
        onAccepted: App.exportQrPngToFile(dialogPopup.profileId, dialogPopup.asVpnUri, selectedFile)
    }

    contentItem: ColumnLayout {
        id: layout
        spacing: 14

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: qsTr("Export & Share Tunnel")
                font.family: LetheTheme.fontSans
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: LetheTheme.textPrimary
                elide: Text.ElideRight
            }
            LetheButton {
                compact: true
                variant: "ghost"
                iconName: "close"
                tooltipText: qsTr("Close (Esc)")
                onClicked: dialogPopup.open = false
            }
        }

        LetheSegmented {
            model: [qsTr("vpn:// URI (Amnezia)"), qsTr("Native .conf")]
            currentIndex: dialogPopup.asVpnUri ? 0 : 1
            onActivated: function(idx) { dialogPopup.asVpnUri = (idx === 0) }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 16

            ColumnLayout {
                spacing: 6

                Rectangle {
                    Layout.preferredWidth: 196
                    Layout.preferredHeight: 196
                    radius: LetheTheme.radiusMd
                    color: dialogPopup.currentQrUrl.length > 0 ? LetheTheme.qrPaperBg : LetheTheme.bgInput
                    border.width: 1
                    border.color: LetheTheme.borderStrong

                    Image {
                        visible: dialogPopup.currentQrUrl.length > 0
                        anchors.fill: parent
                        anchors.margins: 8
                        source: dialogPopup.currentQrUrl
                        fillMode: Image.PreserveAspectFit
                        smooth: false
                    }

                    Text {
                        visible: dialogPopup.currentQrUrl.length === 0
                        anchors.fill: parent
                        anchors.margins: 14
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        wrapMode: Text.WordWrap
                        text: dialogPopup.exportData.error || qsTr("Payload too large for QR code")
                        font.family: LetheTheme.fontSans
                        font.pixelSize: 11
                        color: LetheTheme.textSecondary
                    }
                }

                // Multi-part QR pagination controls (shown automatically for large AWG 3.1 configs)
                RowLayout {
                    visible: dialogPopup.qrPages.length > 1
                    Layout.preferredWidth: 196
                    spacing: 4

                    LetheButton {
                        compact: true
                        variant: "secondary"
                        text: "‹"
                        enabled: dialogPopup.qrPageIndex > 0
                        onClicked: dialogPopup.qrPageIndex -= 1
                    }
                    Text {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("Part %1/%2").arg(dialogPopup.qrPageIndex + 1).arg(dialogPopup.qrPages.length)
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 11
                        color: LetheTheme.textSecondary
                    }
                    LetheButton {
                        compact: true
                        variant: "secondary"
                        text: "›"
                        enabled: dialogPopup.qrPageIndex + 1 < dialogPopup.qrPages.length
                        onClicked: dialogPopup.qrPageIndex += 1
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: 196
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: dialogPopup.asVpnUri ? qsTr("AMNEZIA COMPATIBLE LINK") : qsTr("WIREGUARD / AWG CONFIG")
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 10
                    font.letterSpacing: 0.8
                    color: LetheTheme.textMuted
                    elide: Text.ElideRight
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
                            selectByMouse: true
                            text: dialogPopup.exportData.payload || ""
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
                enabled: dialogPopup.currentQrUrl.length > 0
                onClicked: saveQrDialog.open()
            }

            Item { Layout.fillWidth: true }

            LetheButton {
                variant: "primary"
                iconName: "copy"
                text: dialogPopup.asVpnUri ? qsTr("Copy vpn://") : qsTr("Copy .conf")
                enabled: (dialogPopup.exportData.payload || "").length > 0
                onClicked: App.copySecretToClipboard(
                    dialogPopup.exportData.payload || "",
                    dialogPopup.asVpnUri ? qsTr("Copied vpn:// link") : qsTr("Copied .conf"))
            }
        }
    }
}
