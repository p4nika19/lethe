import QtQuick
import QtQuick.Layouts
import Theme
import "../Controls"

Rectangle {
    id: sidebar
    property int currentPage: 0
    signal pageSelected(int pageIndex)
    signal importRequested()
    signal keyWorkbenchRequested()

    width: 226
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

            // Minimal geometric Lethe mark
            Rectangle {
                width: 28
                height: 28
                radius: 6
                color: LetheTheme.bgSurface
                border.width: 1
                border.color: LetheTheme.borderStrong

                Canvas {
                    id: logoCanvas
                    anchors.fill: parent
                    onPaint: {
                        var ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        ctx.strokeStyle = LetheTheme.textPrimary
                        ctx.lineWidth = 1.8
                        ctx.lineCap = "square"
                        ctx.beginPath()
                        ctx.moveTo(9, 7)
                        ctx.lineTo(9, 20)
                        ctx.lineTo(19, 20)
                        ctx.stroke()

                        ctx.fillStyle = App.isConnected ? LetheTheme.signalOk : LetheTheme.textMuted
                        ctx.beginPath()
                        ctx.arc(17.5, 10.5, 2.7, 0, Math.PI * 2)
                        ctx.fill()
                    }
                    Connections {
                        target: App
                        function onTelemetryChanged() { logoCanvas.requestPaint() }
                        function onSettingsChanged() { logoCanvas.requestPaint() }
                    }
                }
            }

            Column {
                Layout.fillWidth: true
                spacing: 1
                Text {
                    text: "LETHE"
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    font.letterSpacing: 1.8
                    color: LetheTheme.textPrimary
                }
                Text {
                    text: "AMNEZIAWG · " + App.appVersion
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 10
                    color: LetheTheme.textMuted
                }
            }

            // Theme toggle button
            Rectangle {
                width: 28
                height: 28
                radius: LetheTheme.radiusSm
                color: themeMa.containsMouse ? LetheTheme.bgHover : "transparent"
                border.width: 1
                border.color: themeMa.containsMouse ? LetheTheme.borderSubtle : "transparent"

                LetheIcon {
                    anchors.centerIn: parent
                    name: App.darkMode ? "sun" : "moon"
                    size: 14
                    color: LetheTheme.textSecondary
                }
                MouseArea {
                    id: themeMa
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: App.toggleTheme()
                }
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
                implicitWidth: 34
                variant: "secondary"
                iconName: "key"
                text: ""
                onClicked: sidebar.keyWorkbenchRequested()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: LetheTheme.borderSubtle
        }

        // Navigation rail
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3

            Repeater {
                model: sidebar.navItems

                Rectangle {
                    required property int index
                    required property var modelData

                    readonly property bool active: sidebar.currentPage === index

                    Layout.fillWidth: true
                    height: 34
                    radius: LetheTheme.radiusMd
                    color: active ? LetheTheme.bgSelected : (navMa.containsMouse ? LetheTheme.bgHover : "transparent")
                    border.width: active ? 1 : 0
                    border.color: LetheTheme.borderStrong

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 10

                        LetheIcon {
                            name: modelData.icon
                            size: 15
                            color: active ? LetheTheme.textPrimary : LetheTheme.textSecondary
                        }

                        Text {
                            Layout.fillWidth: true
                            text: modelData.label
                            font.family: LetheTheme.fontSans
                            font.pixelSize: 13
                            font.weight: active ? Font.Medium : Font.Normal
                            color: active ? LetheTheme.textPrimary : LetheTheme.textSecondary
                        }

                        Text {
                            visible: index === 1 && App.profileModel.totalCount > 0
                            text: App.profileModel.totalCount
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            color: LetheTheme.textMuted
                        }
                    }

                    MouseArea {
                        id: navMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: sidebar.pageSelected(index)
                    }
                }
            }
        }

        Item { Layout.fillHeight: true }

        // Daemon status strip
        Rectangle {
            Layout.fillWidth: true
            height: 28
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
                    width: 6
                    height: 6
                    radius: 3
                    color: App.daemonConnected ? LetheTheme.signalOk : LetheTheme.signalWarn
                }

                Text {
                    Layout.fillWidth: true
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
                        width: 7
                        height: 7
                        radius: 3.5
                        color: {
                            if (App.isConnected) return LetheTheme.signalOk
                            if (App.isBusy) return LetheTheme.signalWarn
                            if (App.connectionState === 6) return LetheTheme.signalErr
                            return LetheTheme.textMuted
                        }
                    }

                    Text {
                        Layout.fillWidth: true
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
                        text: App.isConnected
                            ? (App.rxRateText + " ↓")
                            : App.connectionStateText
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 11
                        color: App.isConnected ? LetheTheme.signalOk : LetheTheme.textMuted
                        elide: Text.ElideRight
                    }

                    LetheButton {
                        compact: true
                        implicitHeight: 24
                        implicitWidth: 72
                        variant: App.isConnected ? "danger" : "primary"
                        text: App.isConnected || App.isBusy ? qsTr("Stop") : qsTr("Start")
                        onClicked: App.toggleConnection()
                    }
                }
            }
        }
    }
}
