import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "../Controls"

Rectangle {
    id: sidebar
    property int currentPage: 0
    signal pageSelected(int pageIndex)
    signal importRequested()
    signal keyWorkbenchRequested()

    implicitWidth: 220
    Layout.preferredWidth: 220
    color: LetheTheme.bgSidebar

    readonly property var navItems: [
        { label: qsTr("Overview"),      icon: "overview",    shortcut: "1" },
        { label: qsTr("Tunnels"),       icon: "tunnels",     shortcut: "2" },
        { label: qsTr("Obfuscation"),   icon: "obfuscation", shortcut: "3" },
        { label: qsTr("Split & Guard"), icon: "split",       shortcut: "4" },
        { label: qsTr("Diagnostics"),   icon: "diagnostics", shortcut: "5" },
        { label: qsTr("Logs"),          icon: "logs",        shortcut: "6" },
        { label: qsTr("Settings"),      icon: "settings",    shortcut: "7" }
    ]

    // Right hairline border
    Rectangle {
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 1
        color: LetheTheme.borderSubtle
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 12

        // Wordmark header
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 2
            spacing: 10

            // Declarative geometric Lethe mark (zero Canvas texture / zero periodic repaints)
            Rectangle {
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
                radius: 6
                color: LetheTheme.bgSurface
                border.width: 1
                border.color: App.isConnected ? LetheTheme.signalOkBorder : LetheTheme.borderStrong

                // Vertical stem of 'L'
                Rectangle {
                    x: 8
                    y: 7
                    width: 2.2
                    height: 14
                    color: LetheTheme.textPrimary
                }
                // Horizontal foot of 'L'
                Rectangle {
                    x: 8
                    y: 19
                    width: 11.5
                    height: 2.2
                    color: LetheTheme.textPrimary
                }
                // Status beacon dot
                Rectangle {
                    x: 15
                    y: 8
                    width: 5.5
                    height: 5.5
                    radius: 2.75
                    color: App.isConnected ? LetheTheme.signalOk : LetheTheme.textMuted
                    Behavior on color { ColorAnimation { duration: 150 } }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 1
                Text {
                    Layout.fillWidth: true
                    text: "LETHE"
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    font.letterSpacing: 1.8
                    color: LetheTheme.textPrimary
                }
                Text {
                    Layout.fillWidth: true
                    text: "AMNEZIAWG · " + App.appVersion
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 10
                    color: LetheTheme.textMuted
                    elide: Text.ElideRight
                }
            }

            LetheButton {
                compact: true
                variant: "ghost"
                iconName: App.darkMode ? "sun" : "moon"
                text: ""
                tooltipText: App.darkMode ? qsTr("Switch to Light theme") : qsTr("Switch to Dark theme")
                onClicked: App.toggleTheme()
            }
        }

        // Quick action strip
        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            LetheButton {
                Layout.fillWidth: true
                compact: true
                variant: "secondary"
                iconName: "plus"
                text: qsTr("Import")
                onClicked: sidebar.importRequested()
            }

            LetheButton {
                compact: true
                variant: "secondary"
                iconName: "key"
                text: ""
                tooltipText: qsTr("Cryptographic Key Workbench")
                onClicked: sidebar.keyWorkbenchRequested()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: LetheTheme.borderSubtle
        }

        // Navigation rail (keyboard-focusable AbstractButtons)
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3

            Repeater {
                model: sidebar.navItems

                AbstractButton {
                    id: navBtn
                    required property int index
                    required property var modelData

                    readonly property bool active: sidebar.currentPage === index

                    Layout.fillWidth: true
                    Layout.preferredHeight: 34
                    hoverEnabled: true
                    Accessible.name: modelData.label
                    onClicked: sidebar.pageSelected(index)

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }

                    background: Rectangle {
                        radius: LetheTheme.radiusMd
                        color: navBtn.active
                            ? LetheTheme.bgSelected
                            : (navBtn.hovered ? LetheTheme.bgHover : "transparent")
                        border.width: navBtn.visualFocus ? 2 : (navBtn.active ? 1 : 0)
                        border.color: navBtn.visualFocus ? LetheTheme.borderFocus : LetheTheme.borderStrong
                        Behavior on color { ColorAnimation { duration: 95 } }
                    }

                    contentItem: RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 10

                        LetheIcon {
                            name: navBtn.modelData.icon
                            size: 15
                            color: navBtn.active ? LetheTheme.textPrimary : LetheTheme.textSecondary
                        }

                        Text {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: navBtn.modelData.label
                            font.family: LetheTheme.fontSans
                            font.pixelSize: 13
                            font.weight: navBtn.active ? Font.Medium : Font.Normal
                            color: navBtn.active ? LetheTheme.textPrimary : LetheTheme.textSecondary
                            elide: Text.ElideRight
                        }

                        Text {
                            visible: navBtn.index === 1 && App.allProfilesModel.totalCount > 0
                            text: App.allProfilesModel.totalCount
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            color: LetheTheme.textMuted
                        }

                        Text {
                            visible: navBtn.hovered && !(navBtn.index === 1 && App.allProfilesModel.totalCount > 0)
                            text: "^" + navBtn.modelData.shortcut
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            color: LetheTheme.textMuted
                        }
                    }
                }
            }
        }

        Item { Layout.fillHeight: true }

        // Daemon status strip
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 28
            radius: LetheTheme.radiusSm
            color: LetheTheme.bgInput
            border.width: 1
            border.color: LetheTheme.borderSubtle

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 9
                anchors.rightMargin: 9
                spacing: 7

                Rectangle {
                    Layout.preferredWidth: 6
                    Layout.preferredHeight: 6
                    radius: 3
                    color: App.daemonConnected ? LetheTheme.signalOk : LetheTheme.signalWarn
                }

                Text {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: App.simulationMode ? qsTr("Simulation Backend") : App.daemonModeLabel
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 11
                    color: LetheTheme.textSecondary
                    elide: Text.ElideRight
                }
            }
        }

        // Bottom Active Tunnel Mini-Bar
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 74
            radius: LetheTheme.radiusMd
            color: LetheTheme.bgSurface
            border.width: 1
            border.color: App.isConnected ? LetheTheme.signalOkBorder : LetheTheme.borderSubtle

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 6

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 7

                    Rectangle {
                        id: miniBeacon
                        Layout.preferredWidth: 7
                        Layout.preferredHeight: 7
                        radius: 3.5
                        color: {
                            if (App.isConnected) return LetheTheme.signalOk
                            if (App.isBusy || App.elevatingDaemon) return LetheTheme.signalWarn
                            if (App.connectionState === 6) return LetheTheme.signalErr
                            return LetheTheme.textMuted
                        }
                        SequentialAnimation on opacity {
                            running: App.isBusy || App.elevatingDaemon
                            loops: Animation.Infinite
                            NumberAnimation { to: 0.35; duration: 550 }
                            NumberAnimation { to: 1.0; duration: 550 }
                            onRunningChanged: if (!running) miniBeacon.opacity = 1.0
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: App.isConnected ? App.activeProfileName : App.selectedProfileName
                        font.family: LetheTheme.fontSans
                        font.pixelSize: 12
                        font.weight: Font.Medium
                        color: LetheTheme.textPrimary
                        elide: Text.ElideRight
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6

                    Text {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: App.isConnected
                            ? App.rxRateText
                            : App.connectionStateText
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 11
                        color: App.isConnected ? LetheTheme.signalOk : LetheTheme.textMuted
                        elide: Text.ElideRight
                    }

                    LetheButton {
                        compact: true
                        Layout.preferredHeight: 24
                        Layout.preferredWidth: 74
                        variant: App.isConnected ? "danger" : ((App.isBusy || App.elevatingDaemon) ? "secondary" : "primary")
                        text: App.isConnected ? qsTr("Stop") : (App.isBusy ? qsTr("Cancel") : qsTr("Start"))
                        enabled: (App.selectedProfileId.length > 0 || App.isConnected || App.isBusy) && !App.elevatingDaemon
                        onClicked: App.toggleConnection()
                    }
                }
            }
        }
    }
}
