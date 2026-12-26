import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Theme
import "../Controls"

Item {
    id: page

    property bool stickToBottom: true

    FileDialog {
        id: exportLogDialog
        fileMode: FileDialog.SaveFile
        title: qsTr("Export Redacted Logs")
        nameFilters: [qsTr("Log File (*.log *.txt)")]
        onAccepted: App.exportLogsToFile(selectedFile)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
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
                    text: qsTr("Structured Event Log")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: LetheTheme.textPrimary
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Private keys, PSKs, HeaderProtectionKeys, and vpn:// links are automatically redacted.")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 12
                    color: LetheTheme.textSecondary
                    wrapMode: Text.WordWrap
                }
            }

            LetheButton {
                compact: true
                variant: App.logModel.paused ? "primary" : "secondary"
                iconName: App.logModel.paused ? "play" : "pause"
                text: App.logModel.paused ? qsTr("Resume") : qsTr("Pause")
                onClicked: App.logModel.paused = !App.logModel.paused
            }
            LetheButton {
                compact: true
                variant: "secondary"
                iconName: "copy"
                text: qsTr("Copy")
                onClicked: App.copyLogsToClipboard()
            }
            LetheButton {
                compact: true
                variant: "secondary"
                iconName: "download"
                text: qsTr("Export")
                onClicked: exportLogDialog.open()
            }
            LetheButton {
                compact: true
                variant: "ghost"
                iconName: "trash"
                text: qsTr("Clear")
                onClicked: App.clearLogs()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            LetheSegmented {
                model: [qsTr("All"), qsTr("Info+"), qsTr("Warn+"), qsTr("Error")]
                currentIndex: App.logModel.minLevel
                onActivated: function(idx) { App.logModel.minLevel = idx }
            }

            LetheField {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                placeholderText: qsTr("Filter component or message...")
                text: App.logModel.searchQuery
                onTextChanged: App.logModel.searchQuery = text
            }

            Text {
                text: qsTr("%1 entries").arg(App.logModel.count)
                font.family: LetheTheme.fontMono
                font.pixelSize: 11
                color: LetheTheme.textMuted
            }
        }

        LethePanel {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: LetheTheme.bgInput

            Text {
                visible: logList.count === 0
                anchors.centerIn: parent
                text: App.logModel.searchQuery.length > 0
                    ? qsTr("No log entries match '%1'").arg(App.logModel.searchQuery)
                    : qsTr("No log entries recorded yet")
                font.family: LetheTheme.fontSans
                font.pixelSize: 12
                color: LetheTheme.textMuted
            }

            ListView {
                id: logList
                anchors.fill: parent
                anchors.margins: 8
                clip: true
                spacing: 3
                model: App.logModel
                ScrollBar.vertical: ScrollBar {
                    policy: logList.contentHeight > logList.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                }

                onMovementEnded: {
                    page.stickToBottom = atYEnd
                }
                onContentYChanged: {
                    if (dragging || flicking) {
                        page.stickToBottom = atYEnd
                    }
                }
                onCountChanged: {
                    if (!App.logModel.paused && page.stickToBottom && count > 0) {
                        positionViewAtEnd()
                    }
                }

                delegate: Rectangle {
                    required property string timestamp
                    required property string level
                    required property int levelIndex
                    required property string component
                    required property string message

                    width: ListView.view.width - (logList.contentHeight > logList.height ? 12 : 0)
                    implicitHeight: logRow.implicitHeight + 4
                    radius: 3
                    color: lineMa.containsMouse ? LetheTheme.bgHover : "transparent"

                    MouseArea {
                        id: lineMa
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: App.copyToClipboard(
                            timestamp + " [" + level + "] [" + component + "] " + message,
                            qsTr("Log entry copied"))
                    }

                    RowLayout {
                        id: logRow
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: 4
                        anchors.rightMargin: 4
                        spacing: 10

                        Text {
                            Layout.preferredWidth: 86
                            Layout.alignment: Qt.AlignTop
                            text: timestamp
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 11
                            color: LetheTheme.textMuted
                        }

                        Text {
                            Layout.preferredWidth: 44
                            Layout.alignment: Qt.AlignTop
                            text: level
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            color: {
                                if (levelIndex === 3) return LetheTheme.signalErr
                                if (levelIndex === 2) return LetheTheme.signalWarn
                                if (levelIndex === 1) return LetheTheme.signalOk
                                return LetheTheme.textMuted
                            }
                        }

                        Text {
                            Layout.preferredWidth: 84
                            Layout.alignment: Qt.AlignTop
                            text: component
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 11
                            color: LetheTheme.textSecondary
                            elide: Text.ElideRight
                        }

                        Text {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.alignment: Qt.AlignTop
                            text: message
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 12
                            color: LetheTheme.textPrimary
                            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                        }
                    }
                }
            }
        }
    }
}
