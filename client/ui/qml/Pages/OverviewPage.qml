import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "../Controls"
import "../Components"

Item {
    id: page
    signal importRequested()
    signal openTunnelsRequested()
    signal openSplitRequested()

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: 16

        // Top Connection Instrument Strip
        LethePanel {
            Layout.fillWidth: true
            implicitHeight: 82

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 18
                anchors.rightMargin: 18
                spacing: 16

                // Status beacon
                Rectangle {
                    width: 10
                    height: 10
                    radius: 5
                    color: {
                        if (App.isConnected) return LetheTheme.signalOk
                        if (App.isBusy) return LetheTheme.signalWarn
                        if (App.connectionState === 6) return LetheTheme.signalErr
                        return LetheTheme.textMuted
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4

                    RowLayout {
                        spacing: 8
                        Text {
                            text: App.isConnected ? App.activeProfileName : App.selectedProfileName
                            font.family: LetheTheme.fontSans
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                            color: LetheTheme.textPrimary
                            elide: Text.ElideRight
                        }

                        LetheBadge {
                            visible: App.selectedProfileId.length > 0
                            text: App.selectedProfileVersion
                            tone: App.isConnected ? "ok" : "neutral"
                        }

                        LetheBadge {
                            visible: App.simulationMode
                            text: qsTr("SIMULATION")
                            tone: "warn"
                        }
                    }

                    RowLayout {
                        spacing: 12
                        Text {
                            text: App.selectedProfileEndpoint
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 12
                            color: LetheTheme.textSecondary
                        }
                        Text {
                            text: "·"
                            color: LetheTheme.textMuted
                        }
                        Text {
                            text: App.isConnected
                                ? qsTr("Active via %1 (%2)").arg(App.activeBackendName).arg(App.activeInterfaceName)
                                : App.connectionStateText
                            font.family: LetheTheme.fontSans
                            font.pixelSize: 12
                            color: App.isConnected ? LetheTheme.signalOk : LetheTheme.textSecondary
                        }
                    }
                }

                LetheButton {
                    implicitWidth: 152
                    implicitHeight: 38
                    variant: App.isConnected ? "danger" : (App.isBusy || App.elevatingDaemon ? "secondary" : "primary")
                    text: App.elevatingDaemon
                        ? qsTr("Authorizing...")
                        : (App.isConnected ? qsTr("Disconnect") : (App.isBusy ? qsTr("Cancel") : qsTr("Connect Tunnel")))
                    enabled: (App.selectedProfileId.length > 0 || App.isConnected || App.isBusy) && !App.elevatingDaemon
                    onClicked: App.toggleConnection()
                }
            }
        }

        // Simulation Mode Warning Banner (never confuse simulation with real VPN routing)
        Rectangle {
            visible: App.simulationMode
            Layout.fillWidth: true
            implicitHeight: Math.max(42, simBannerRow.implicitHeight + 14)
            radius: LetheTheme.radiusMd
            color: LetheTheme.signalWarnBg
            border.width: 1
            border.color: LetheTheme.signalWarnBorder

            RowLayout {
                id: simBannerRow
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 10
                anchors.topMargin: 7
                anchors.bottomMargin: 7
                spacing: 10

                LetheIcon { name: "alert"; size: 15; color: LetheTheme.signalWarn }

                Text {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: qsTr("Simulation mode is active — real browser/system traffic is NOT routed through VPN.")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 12
                    color: LetheTheme.textPrimary
                    wrapMode: Text.WordWrap
                }

                LetheButton {
                    compact: true
                    variant: "secondary"
                    text: qsTr("Disable Simulation")
                    onClicked: {
                        if (App.isConnected || App.isBusy) {
                            App.disconnectTunnel()
                        }
                        App.simulationMode = false
                    }
                }
            }
        }

        // 4-Column Tabular Telemetry Strip
        LethePanel {
            Layout.fillWidth: true
            implicitHeight: 74

            RowLayout {
                anchors.fill: parent
                spacing: 0

                Repeater {
                    model: [
                        { label: qsTr("DOWNLINK"),  value: App.rxRateText,        sub: qsTr("Total %1").arg(App.rxTotalText) },
                        { label: qsTr("UPLINK"),    value: App.txRateText,        sub: qsTr("Total %1").arg(App.txTotalText) },
                        { label: qsTr("UPTIME"),    value: App.uptimeText,        sub: qsTr("Interface %1").arg(App.activeInterfaceName) },
                        { label: qsTr("HANDSHAKE"), value: App.handshakeAgeText,  sub: qsTr("MTU %1").arg(App.selectedProfileMtu) }
                    ]

                    Item {
                        required property int index
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        Rectangle {
                            visible: index > 0
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            anchors.topMargin: 12
                            anchors.bottomMargin: 12
                            width: 1
                            color: LetheTheme.borderSubtle
                        }

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 16
                            anchors.rightMargin: 14
                            anchors.topMargin: 11
                            anchors.bottomMargin: 11
                            spacing: 2

                            Text {
                                text: modelData.label
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                                font.letterSpacing: 1.0
                                color: LetheTheme.textMuted
                            }
                            Text {
                                text: modelData.value
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 16
                                font.weight: Font.Medium
                                color: LetheTheme.textPrimary
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Text {
                                text: modelData.sub
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 11
                                color: LetheTheme.textSecondary
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }
                    }
                }
            }
        }

        // Live Throughput Oscilloscope
        LethePanel {
            Layout.fillWidth: true
            Layout.preferredHeight: 188

            ThroughputGraph {
                anchors.fill: parent
                anchors.margins: 14
                rxData: App.rxHistory
                txData: App.txHistory
                maxRate: App.maxHistoryRate
                active: App.isConnected
            }
        }

        // Bottom Two-Column Split: Quick Switcher + Session Posture
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 16

            // Left: Quick Tunnel Switcher
            LethePanel {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredWidth: 55

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: qsTr("TUNNELS")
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
                            iconName: "refresh"
                            text: App.benchmarkRunning
                                ? qsTr("Ping %1/%2").arg(App.benchmarkCompleted).arg(App.benchmarkTotal)
                                : qsTr("Ping All")
                            enabled: !App.benchmarkRunning && App.profileModel.totalCount > 0
                            onClicked: App.benchmarkProfiles()
                        }
                        LetheButton {
                            compact: true
                            variant: "ghost"
                            iconName: "plus"
                            text: qsTr("Import")
                            onClicked: page.importRequested()
                        }
                        LetheButton {
                            compact: true
                            variant: "ghost"
                            text: qsTr("Manage")
                            onClicked: page.openTunnelsRequested()
                        }
                    }

                    // Empty state
                    Item {
                        visible: App.profileModel.totalCount === 0
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ColumnLayout {
                            anchors.centerIn: parent
                            width: Math.min(parent.width - 24, 340)
                            spacing: 10

                            Text {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("No tunnels configured yet")
                                font.family: LetheTheme.fontSans
                                font.pixelSize: 14
                                font.weight: Font.Medium
                                color: LetheTheme.textPrimary
                            }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                text: qsTr("Import an AmneziaWG .conf file, vpn:// URI, or QR screenshot — or generate an AWG 3.1 Lab sample to explore the client.")
                                font.family: LetheTheme.fontSans
                                font.pixelSize: 12
                                color: LetheTheme.textSecondary
                            }
                            RowLayout {
                                Layout.alignment: Qt.AlignHCenter
                                spacing: 8
                                LetheButton {
                                    variant: "primary"
                                    compact: true
                                    text: qsTr("Import Config")
                                    onClicked: page.importRequested()
                                }
                                LetheButton {
                                    variant: "secondary"
                                    compact: true
                                    text: qsTr("Load AWG 3.1 Sample")
                                    onClicked: App.createSampleLabProfile()
                                }
                            }
                        }
                    }

                    ListView {
                        visible: App.profileModel.totalCount > 0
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
                            required property bool isActive
                            required property bool isSelected

                            width: ListView.view.width
                            height: 44
                            radius: LetheTheme.radiusSm
                            color: isSelected ? LetheTheme.bgSelected : (rowMa.containsMouse ? LetheTheme.bgHover : "transparent")
                            border.width: isActive ? 1 : (isSelected ? 1 : 0)
                            border.color: isActive ? LetheTheme.signalOkBorder : LetheTheme.borderStrong

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                spacing: 10

                                Rectangle {
                                    width: 7
                                    height: 7
                                    radius: 3.5
                                    color: isActive ? LetheTheme.signalOk : LetheTheme.borderStrong
                                }

                                Column {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Text {
                                        text: name
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 13
                                        font.weight: isSelected || isActive ? Font.Medium : Font.Normal
                                        color: LetheTheme.textPrimary
                                        elide: Text.ElideRight
                                        width: parent.width
                                    }
                                    Text {
                                        text: endpoint
                                        font.family: LetheTheme.fontMono
                                        font.pixelSize: 11
                                        color: LetheTheme.textMuted
                                        elide: Text.ElideRight
                                        width: parent.width
                                    }
                                }

                                Text {
                                    visible: pingMs !== -1
                                    text: pingMs >= 0
                                        ? (pingMs + " ms")
                                        : (pingMs === -3 ? "..." : qsTr("Timeout"))
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 11
                                    color: pingMs === -3
                                        ? LetheTheme.textMuted
                                        : (pingMs === -2
                                            ? LetheTheme.signalErr
                                            : (pingMs < 80 ? LetheTheme.signalOk : (pingMs < 180 ? LetheTheme.signalWarn : LetheTheme.signalErr)))
                                }

                                LetheBadge {
                                    text: versionTag
                                    tone: isActive ? "ok" : "neutral"
                                }
                            }

                            MouseArea {
                                id: rowMa
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: App.selectProfile(profileId)
                                onDoubleClicked: App.connectProfile(profileId)
                            }
                        }
                    }
                }
            }

            // Right: Session & Security Posture
            LethePanel {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredWidth: 45

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: qsTr("SESSION & SECURITY")
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.0
                            color: LetheTheme.textMuted
                        }
                        Item { Layout.fillWidth: true }
                        LetheBadge {
                            text: App.killSwitchArmed ? qsTr("GUARD ARMED") : qsTr("GUARD IDLE")
                            tone: App.killSwitchArmed ? "ok" : "neutral"
                        }
                    }

                    Repeater {
                        model: [
                            { k: qsTr("TUNNEL IP"),     v: App.selectedProfileIp },
                            { k: qsTr("DNS"),           v: App.selectedProfileDns },
                            { k: qsTr("OBFUSCATION"),   v: App.selectedProfileObfSummary },
                            { k: qsTr("CIPHER SUITE"),  v: "Noise_IKpsk2 · ChaCha20 · BLAKE2s" }
                        ]

                        RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 8

                            Text {
                                Layout.preferredWidth: 108
                                text: modelData.k
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                color: LetheTheme.textMuted
                                elide: Text.ElideRight
                            }
                            Text {
                                Layout.fillWidth: true
                                text: modelData.v
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 12
                                color: LetheTheme.textPrimary
                                elide: Text.ElideRight
                                horizontalAlignment: Text.AlignRight
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 1
                        color: LetheTheme.borderSubtle
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text {
                                text: qsTr("Kill Switch (nftables)")
                                font.family: LetheTheme.fontSans
                                font.pixelSize: 13
                                color: LetheTheme.textPrimary
                            }
                            Text {
                                text: App.killSwitchStrict ? qsTr("Strict lockdown active") : qsTr("Blocks leaks while connected")
                                font.family: LetheTheme.fontSans
                                font.pixelSize: 11
                                color: LetheTheme.textMuted
                            }
                        }
                        LetheToggle {
                            checked: App.killSwitchEnabled
                            onToggled: App.killSwitchEnabled = checked
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Column {
                            Layout.fillWidth: true
                            Text {
                                text: qsTr("Split Tunneling")
                                font.family: LetheTheme.fontSans
                                font.pixelSize: 13
                                color: LetheTheme.textPrimary
                            }
                            Text {
                                text: App.splitMode === 0
                                    ? qsTr("All traffic routed via tunnel")
                                    : (App.splitMode === 1
                                        ? qsTr("Include-only (%1 rules)").arg(App.splitExcludedApps.length + App.splitCidrs.length + App.splitDomains.length + App.splitAppCgroups.length)
                                        : qsTr("Exclude-listed (%1 rules)").arg(App.splitExcludedApps.length + App.splitCidrs.length + App.splitDomains.length + App.splitAppCgroups.length))
                                font.family: LetheTheme.fontSans
                                font.pixelSize: 11
                                color: LetheTheme.textMuted
                            }
                        }
                        LetheButton {
                            compact: true
                            variant: "secondary"
                            text: qsTr("Configure")
                            onClicked: page.openSplitRequested()
                        }
                    }

                    Item { Layout.fillHeight: true }
                }
            }
        }
    }
}
