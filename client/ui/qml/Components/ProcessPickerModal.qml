import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "../Controls"

Item {
    id: modal
    property bool open: false
    property string query: ""

    visible: open
    anchors.fill: parent
    z: 55

    onOpenChanged: {
        if (open) {
            query = ""
            searchField.text = ""
            App.refreshActiveProcesses()
        }
    }

    function filteredProcesses() {
        var all = App.activeProcesses || []
        var q = query.trim().toLowerCase()
        if (q.length === 0) return all
        var res = []
        for (var i = 0; i < all.length; ++i) {
            var item = all[i]
            if ((item.name && item.name.toLowerCase().indexOf(q) >= 0)
                || (item.path && item.path.toLowerCase().indexOf(q) >= 0)) {
                res.push(item)
            }
        }
        return res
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
        width: Math.min(parent.width - 64, 660)
        height: Math.min(parent.height - 80, 540)
        anchors.centerIn: parent
        radius: LetheTheme.radiusLg
        color: LetheTheme.bgSurface
        border.width: 1
        border.color: LetheTheme.borderStrong

        MouseArea {
            anchors.fill: parent
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 20
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 2
                    Text {
                        Layout.fillWidth: true
                        text: App.splitMode === 1
                            ? qsTr("Select Running Process to Route via VPN")
                            : qsTr("Select Running Process to Exclude")
                        font.family: LetheTheme.fontSans
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        color: LetheTheme.textPrimary
                        elide: Text.ElideRight
                    }
                    Text {
                        Layout.fillWidth: true
                        text: App.splitMode === 1
                            ? qsTr("Saves the canonical executable path permanently — only selected apps route through VPN via cgroup v2. New connections apply immediately.")
                            : qsTr("Saves the canonical executable path permanently — traffic from this app will bypass the VPN via cgroup v2. New connections apply immediately.")
                        font.family: LetheTheme.fontSans
                        font.pixelSize: 12
                        color: LetheTheme.textSecondary
                        wrapMode: Text.WordWrap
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

                LetheField {
                    id: searchField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Search by process name or executable path...")
                    onTextChanged: modal.query = text
                }

                LetheButton {
                    compact: true
                    variant: "secondary"
                    iconName: "refresh"
                    text: qsTr("Refresh")
                    onClicked: App.refreshActiveProcesses()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: LetheTheme.radiusSm
                color: LetheTheme.bgInput
                border.width: 1
                border.color: LetheTheme.borderSubtle
                clip: true

                ListView {
                    id: procList
                    anchors.fill: parent
                    anchors.margins: 6
                    clip: true
                    spacing: 4
                    model: modal.filteredProcesses()

                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 50
                        radius: LetheTheme.radiusSm
                        color: modelData.excluded
                            ? LetheTheme.signalOkBg
                            : (rowMa.containsMouse ? LetheTheme.bgHover : LetheTheme.bgSurface)
                        border.width: 1
                        border.color: modelData.excluded ? LetheTheme.signalOkBorder : LetheTheme.borderSubtle

                        MouseArea {
                            id: rowMa
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: App.toggleExcludedApp(modelData.path)
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            spacing: 10

                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 2

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Text {
                                        text: modelData.name
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                        color: LetheTheme.textPrimary
                                    }
                                    LetheBadge {
                                        visible: modelData.count > 1
                                        text: qsTr("%1 proc").arg(modelData.count)
                                    }
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: modelData.path
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 11
                                    color: LetheTheme.textSecondary
                                    elide: Text.ElideMiddle
                                }
                            }

                            LetheButton {
                                compact: true
                                implicitWidth: 112
                                variant: modelData.excluded ? "signal" : "secondary"
                                iconName: modelData.excluded ? "check" : "plus"
                                text: App.splitMode === 1
                                    ? (modelData.excluded ? qsTr("Via VPN") : qsTr("Add to VPN"))
                                    : (modelData.excluded ? qsTr("Excluded") : qsTr("Exclude"))
                                onClicked: App.toggleExcludedApp(modelData.path)
                            }
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Text {
                    text: App.splitMode === 1
                        ? qsTr("VPN-only apps saved permanently: %1").arg(App.splitExcludedApps.length)
                        : qsTr("Excluded apps saved permanently: %1").arg(App.splitExcludedApps.length)
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 11
                    color: LetheTheme.textSecondary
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
