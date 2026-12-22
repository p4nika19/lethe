import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Theme
import "../Controls"

Item {
    id: page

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
                    elide: Text.ElideRight
                }
            }

            LetheButton {
                compact: true
                variant: App.logModel.paused ? "primary" : "secondary"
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
                model: [qsTr("All"), "Info+", "Warn+", qsTr("Error")]
                currentIndex: App.logModel.minLevel
                onActivated: function(idx) { App.logModel.minLevel = idx }
            }

            LetheField {
                Layout.fillWidth: true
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

            ListView {
                id: logList
                anchors.fill: parent
                anchors.margins: 8
                clip: true
                spacing: 2
                model: App.logModel

                onCountChanged: {
                    if (!App.logModel.paused && count > 0) {
                        positionViewAtEnd()
                    }
                }

                delegate: RowLayout {
                    required property string timestamp
                    required property string level
                    required property int levelIndex
                    required property string component
                    required property string message

                    width: ListView.view.width
                    spacing: 10

                    Text {
                        Layout.preferredWidth: 86
                        text: timestamp
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 11
                        color: LetheTheme.textMuted
                    }

                    Text {
                        Layout.preferredWidth: 44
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
                        text: component
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 11
                        color: LetheTheme.textSecondary
                        elide: Text.ElideRight
                    }

                    Text {
                        Layout.fillWidth: true
                        text: message
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 12
                        color: LetheTheme.textPrimary
                        wrapMode: Text.WrapAnywhere
                    }
                }
            }
        }
    }
}
