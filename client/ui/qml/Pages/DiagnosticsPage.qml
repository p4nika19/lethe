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
                enabled: !App.benchmarkRunning && App.profileModel.totalCount > 0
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
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 6
                        model: App.doctorChecks

                        delegate: Rectangle {
                            required property var modelData
                            width: ListView.view.width
                            implicitHeight: chkCol.implicitHeight + 16
                            radius: LetheTheme.radiusSm
                            color: LetheTheme.bgInput
                            border.width: 1
                            border.color: LetheTheme.borderSubtle

                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 10

                                Rectangle {
                                    width: 8
                                    height: 8
                                    radius: 4
                                    color: modelData.ok ? LetheTheme.signalOk : LetheTheme.signalWarn
                                }

                                Column {
                                    id: chkCol
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        text: modelData.name
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                        color: LetheTheme.textPrimary
                                    }
                                    Text {
                                        text: modelData.detail
                                        font.family: LetheTheme.fontMono
                                        font.pixelSize: 11
                                        color: LetheTheme.textSecondary
                                        wrapMode: Text.WordWrap
                                        width: parent.width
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
                Layout.preferredWidth: 50
                spacing: 14

                LethePanel {
                    Layout.fillWidth: true
                    implicitHeight: 88

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 16

                        Column {
                            Layout.fillWidth: true
                            spacing: 4
                            Text {
                                text: qsTr("EXTERNAL IPv4")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.letterSpacing: 0.8
                                color: LetheTheme.textMuted
                            }
                            Text {
                                text: App.publicIp
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 16
                                font.weight: Font.Medium
                                color: LetheTheme.textPrimary
                            }
                        }

                        Rectangle {
                            width: 1
                            Layout.fillHeight: true
                            color: LetheTheme.borderSubtle
                        }

                        Column {
                            Layout.fillWidth: true
                            spacing: 4
                            Text {
                                text: qsTr("DNS RESOLVER PROBE")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.letterSpacing: 0.8
                                color: LetheTheme.textMuted
                            }
                            Text {
                                text: App.dnsProbeText
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 13
                                color: LetheTheme.textPrimary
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
                                text: qsTr("ENDPOINT LATENCY BENCHMARK")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                                font.letterSpacing: 1.0
                                color: LetheTheme.textMuted
                            }
                            Item { Layout.fillWidth: true }
                            LetheButton {
                                compact: true
                                variant: "ghost"
                                text: qsTr("Sort Fastest")
                                onClicked: App.profileModel.sortByLatency()
                            }
                        }

                        ListView {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            spacing: 4
                            model: App.profileModel

                            delegate: Rectangle {
                                required property string profileId
                                required property string name
                                required property string endpoint
                                required property string versionTag
                                required property int pingMs

                                width: ListView.view.width
                                height: 42
                                radius: LetheTheme.radiusSm
                                color: LetheTheme.bgInput
                                border.width: 1
                                border.color: LetheTheme.borderSubtle

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 8
                                    spacing: 10

                                    Column {
                                        Layout.fillWidth: true
                                        Text {
                                            text: name
                                            font.family: LetheTheme.fontSans
                                            font.pixelSize: 12
                                            font.weight: Font.Medium
                                            color: LetheTheme.textPrimary
                                            elide: Text.ElideRight
                                            width: parent.width
                                        }
                                        Text {
                                            text: endpoint
                                            font.family: LetheTheme.fontMono
                                            font.pixelSize: 10
                                            color: LetheTheme.textMuted
                                        }
                                    }

                                    LetheBadge {
                                        text: pingMs >= 0
                                            ? (pingMs + " ms")
                                            : (pingMs === -3 ? "..." : (pingMs === -2 ? qsTr("Timeout") : "—"))
                                        tone: pingMs === -2
                                            ? "err"
                                            : (pingMs < 0 ? "neutral" : (pingMs < 80 ? "ok" : (pingMs < 180 ? "warn" : "err")))
                                    }

                                    LetheButton {
                                        compact: true
                                        implicitHeight: 24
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
