import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "../Controls"

Item {
    id: page

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: 16

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 2
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Network Diagnostics & System Doctor")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: LetheTheme.textPrimary
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Verify Linux tunnel dependencies, benchmark endpoint RTT, and inspect external IP/DNS.")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 12
                    color: LetheTheme.textSecondary
                    elide: Text.ElideRight
                }
            }

            LetheButton {
                compact: true
                variant: "secondary"
                iconName: "refresh"
                text: qsTr("Doctor")
                onClicked: App.runDoctor()
            }
            LetheButton {
                compact: true
                variant: "secondary"
                text: App.probeRunning ? qsTr("Probing...") : qsTr("Check IP")
                enabled: !App.probeRunning
                onClicked: App.checkPublicIp()
            }
            LetheButton {
                compact: true
                variant: "primary"
                text: App.benchmarkRunning
                    ? qsTr("Pinging %1/%2...").arg(App.benchmarkCompleted).arg(App.benchmarkTotal)
                    : qsTr("Ping All")
                enabled: !App.benchmarkRunning && App.allProfilesModel.totalCount > 0
                onClicked: App.benchmarkProfiles()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 16

            // Left: Environment Doctor
            LethePanel {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: 50

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 10

                    Text {
                        text: qsTr("LINUX ENVIRONMENT DOCTOR")
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.0
                        color: LetheTheme.textMuted
                    }

                    ListView {
                        id: doctorList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 6
                        model: App.doctorChecks
                        ScrollBar.vertical: ScrollBar {
                            policy: doctorList.contentHeight > doctorList.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                        }

                        delegate: Rectangle {
                            required property var modelData
                            width: ListView.view.width - (doctorList.contentHeight > doctorList.height ? 10 : 0)
                            implicitHeight: chkCol.implicitHeight + 20
                            radius: LetheTheme.radiusSm
                            color: LetheTheme.bgInput
                            border.width: 1
                            border.color: LetheTheme.borderSubtle

                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 10

                                Rectangle {
                                    Layout.preferredWidth: 8
                                    Layout.preferredHeight: 8
                                    radius: 4
                                    color: modelData.severity === "err"
                                        ? LetheTheme.signalErr
                                        : (modelData.ok ? LetheTheme.signalOk : LetheTheme.signalWarn)
                                }

                                ColumnLayout {
                                    id: chkCol
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 2
                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.name
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                        color: LetheTheme.textPrimary
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.detail
                                        font.family: LetheTheme.fontMono
                                        font.pixelSize: 11
                                        color: LetheTheme.textSecondary
                                        wrapMode: Text.WordWrap
                                    }
                                }
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 54
                        radius: LetheTheme.radiusSm
                        color: LetheTheme.bgElevated
                        border.width: 1
                        border.color: LetheTheme.borderSubtle

                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 10
                            spacing: 8
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 2
                                Text {
                                    Layout.fillWidth: true
                                    text: qsTr("PRIVILEGED DAEMON SERVICE")
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 10
                                    color: LetheTheme.textMuted
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: "sudo systemctl enable --now lethed"
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 11
                                    color: LetheTheme.textPrimary
                                    elide: Text.ElideRight
                                }
                            }
                            LetheButton {
                                compact: true
                                variant: "secondary"
                                iconName: "copy"
                                text: qsTr("Copy")
                                onClicked: App.copyToClipboard("sudo systemctl enable --now lethed", qsTr("Copied systemd command"))
                            }
                        }
                    }
                }
            }

            // Right: Network Probe & Endpoint Benchmark Table
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: 50
                spacing: 14

                LethePanel {
                    Layout.fillWidth: true
                    implicitHeight: 88

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 14

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.preferredWidth: 1
                            spacing: 4
                            Text {
                                Layout.fillWidth: true
                                text: qsTr("EXTERNAL IPv4")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.letterSpacing: 0.8
                                color: LetheTheme.textMuted
                                elide: Text.ElideRight
                            }
                            Text {
                                Layout.fillWidth: true
                                text: App.publicIp
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 16
                                font.weight: Font.Medium
                                color: LetheTheme.textPrimary
                                elide: Text.ElideRight
                            }
                        }

                        Rectangle {
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            color: LetheTheme.borderSubtle
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.preferredWidth: 1
                            spacing: 4
                            Text {
                                Layout.fillWidth: true
                                text: qsTr("DNS RESOLVER PROBE")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.letterSpacing: 0.8
                                color: LetheTheme.textMuted
                                elide: Text.ElideRight
                            }
                            Text {
                                Layout.fillWidth: true
                                text: App.dnsProbeText
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 13
                                color: LetheTheme.textPrimary
                                elide: Text.ElideRight
                            }
                        }
                    }
                }

                LethePanel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 10

                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: qsTr("ENDPOINT LATENCY BENCHMARK")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                                font.letterSpacing: 1.0
                                color: LetheTheme.textMuted
                                elide: Text.ElideRight
                            }
                            LetheButton {
                                compact: true
                                variant: App.allProfilesModel.sortByPing ? "primary" : "ghost"
                                text: qsTr("Sort Fastest")
                                enabled: App.allProfilesModel.totalCount > 0
                                onClicked: App.sortOrPingFastest()
                            }
                        }

                        Item {
                            visible: App.allProfilesModel.totalCount === 0
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Text {
                                anchors.centerIn: parent
                                text: qsTr("Import or create a tunnel profile to benchmark latency")
                                font.family: LetheTheme.fontSans
                                font.pixelSize: 12
                                color: LetheTheme.textMuted
                            }
                        }

                        ListView {
                            id: benchList
                            visible: App.allProfilesModel.totalCount > 0
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            spacing: 4
                            model: App.allProfilesModel
                            ScrollBar.vertical: ScrollBar {
                                policy: benchList.contentHeight > benchList.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                            }

                            delegate: Rectangle {
                                required property string profileId
                                required property string name
                                required property string endpoint
                                required property string versionTag
                                required property int pingMs

                                width: ListView.view.width - (benchList.contentHeight > benchList.height ? 10 : 0)
                                height: 44
                                radius: LetheTheme.radiusSm
                                color: LetheTheme.bgInput
                                border.width: 1
                                border.color: LetheTheme.borderSubtle

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 8
                                    spacing: 10

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        spacing: 1
                                        Text {
                                            Layout.fillWidth: true
                                            text: name
                                            font.family: LetheTheme.fontSans
                                            font.pixelSize: 12
                                            font.weight: Font.Medium
                                            color: LetheTheme.textPrimary
                                            elide: Text.ElideRight
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            text: endpoint
                                            font.family: LetheTheme.fontMono
                                            font.pixelSize: 10
                                            color: LetheTheme.textMuted
                                            elide: Text.ElideRight
                                        }
                                    }

                                    LetheBadge {
                                        text: pingMs >= 0
                                            ? qsTr("%1 ms").arg(pingMs)
                                            : (pingMs === -3 ? "..." : (pingMs === -2 ? qsTr("Timeout") : "—"))
                                        tone: pingMs === -2
                                            ? "err"
                                            : (pingMs < 0 ? "neutral" : (pingMs < 80 ? "ok" : (pingMs < 180 ? "warn" : "err")))
                                    }

                                    LetheButton {
                                        compact: true
                                        Layout.preferredHeight: 24
                                        variant: "secondary"
                                        text: pingMs === -3 ? "..." : qsTr("Ping")
                                        enabled: pingMs !== -3
                                        onClicked: App.probeSingleProfile(profileId)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
