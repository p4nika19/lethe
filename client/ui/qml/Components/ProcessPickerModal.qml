import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "../Controls"

Popup {
    id: dialogPopup
    property bool open: false
    property string query: ""
    property var cachedProcesses: []

    anchors.centerIn: Overlay.overlay
    width: Math.min((Overlay.overlay ? Overlay.overlay.width : 1000) - 64, 680)
    height: Math.min((Overlay.overlay ? Overlay.overlay.height : 700) - 64, 540)
    padding: 20
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    function rebuildFilteredList() {
        const all = App.activeProcesses || []
        const q = query.trim().toLowerCase()
        if (q.length === 0) {
            cachedProcesses = all
            return
        }
        const res = []
        for (let i = 0; i < all.length; ++i) {
            const item = all[i]
            if ((item.name && item.name.toLowerCase().indexOf(q) >= 0)
                || (item.path && item.path.toLowerCase().indexOf(q) >= 0)) {
                res.push(item)
            }
        }
        cachedProcesses = res
    }

    onOpenChanged: {
        if (open) {
            query = ""
            searchField.text = ""
            rebuildFilteredList()
            App.refreshActiveProcessesAsync()
            if (!visible) visible = true
        } else if (visible) {
            close()
        }
    }

    onOpened: {
        searchField.forceActiveFocus()
    }

    onClosed: {
        if (open) open = false
    }

    onQueryChanged: rebuildFilteredList()

    // Rebuild list ONLY when process snapshot count/paths change (not when toggling excluded flag!)
    Connections {
        target: App
        function onActiveProcessesChanged() {
            const next = App.activeProcesses || []
            if (next.length !== dialogPopup.cachedProcesses.length && dialogPopup.query.trim().length === 0) {
                dialogPopup.rebuildFilteredList()
            } else if (dialogPopup.cachedProcesses.length === 0 || dialogPopup.query.trim().length > 0) {
                dialogPopup.rebuildFilteredList()
            } else {
                // Preserve ListView scroll position if exact same process paths are present
                let samePaths = true
                for (let i = 0; i < next.length; ++i) {
                    if (next[i].path !== dialogPopup.cachedProcesses[i].path) {
                        samePaths = false
                        break
                    }
                }
                if (!samePaths) {
                    dialogPopup.rebuildFilteredList()
                }
            }
        }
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
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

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

            LetheField {
                id: searchField
                Layout.fillWidth: true
                placeholderText: qsTr("Search by process name or executable path...")
                onTextChanged: dialogPopup.query = text
            }

            LetheButton {
                compact: true
                variant: "secondary"
                iconName: "refresh"
                text: qsTr("Refresh")
                onClicked: {
                    dialogPopup.cachedProcesses = []
                    App.refreshActiveProcessesAsync()
                }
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

            Text {
                visible: procList.count === 0
                anchors.centerIn: parent
                text: dialogPopup.query.trim().length > 0
                    ? qsTr("No running processes match '%1'").arg(dialogPopup.query.trim())
                    : qsTr("No active user processes detected")
                font.family: LetheTheme.fontSans
                font.pixelSize: 12
                color: LetheTheme.textMuted
            }

            ListView {
                id: procList
                anchors.fill: parent
                anchors.margins: 6
                clip: true
                spacing: 4
                model: dialogPopup.cachedProcesses
                ScrollBar.vertical: ScrollBar {
                    policy: procList.contentHeight > procList.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                }

                delegate: Rectangle {
                    required property var modelData
                    // Bind excluded state directly so toggling never resets ListView scroll position
                    readonly property bool isSelectedApp: App.splitExcludedApps.indexOf(modelData.path) >= 0

                    width: ListView.view.width - (procList.contentHeight > procList.height ? 12 : 0)
                    height: 50
                    radius: LetheTheme.radiusSm
                    color: isSelectedApp
                        ? LetheTheme.signalOkBg
                        : (rowMa.containsMouse ? LetheTheme.bgHover : LetheTheme.bgSurface)
                    border.width: 1
                    border.color: isSelectedApp ? LetheTheme.signalOkBorder : LetheTheme.borderSubtle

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
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    Layout.maximumWidth: implicitWidth
                                    text: modelData.name
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 13
                                    font.weight: Font.Medium
                                    color: LetheTheme.textPrimary
                                    elide: Text.ElideRight
                                }
                                LetheBadge {
                                    id: procBadge
                                    visible: modelData.count > 1
                                    text: qsTr("%1 proc").arg(modelData.count)
                                }
                                Item { Layout.fillWidth: true }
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
                            Layout.minimumWidth: 104
                            variant: isSelectedApp ? "signal" : "secondary"
                            iconName: isSelectedApp ? "check" : "plus"
                            text: App.splitMode === 1
                                ? (isSelectedApp ? qsTr("Via VPN") : qsTr("Add to VPN"))
                                : (isSelectedApp ? qsTr("Excluded") : qsTr("Exclude"))
                            onClicked: App.toggleExcludedApp(modelData.path)
                        }
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: App.splitMode === 1
                    ? qsTr("VPN-only apps saved permanently: %1").arg(App.splitExcludedApps.length)
                    : qsTr("Excluded apps saved permanently: %1").arg(App.splitExcludedApps.length)
                font.family: LetheTheme.fontMono
                font.pixelSize: 11
                color: LetheTheme.textSecondary
                elide: Text.ElideRight
            }
            LetheButton {
                variant: "primary"
                text: qsTr("Done")
                onClicked: dialogPopup.open = false
            }
        }
    }
}
