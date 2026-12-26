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
    signal openLogsRequested()

    readonly property int totalSplitRules: App.splitExcludedApps.length + App.splitCidrs.length
        + App.splitDomains.length + App.splitAppCgroups.length

    component MetricCell: Item {
        property bool showDivider: false
        property string label: ""
        property string value: ""
        property string sub: ""

        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumWidth: 0

        Rectangle {
            visible: showDivider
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
            anchors.leftMargin: 14
            anchors.rightMargin: 12
            anchors.topMargin: 10
            anchors.bottomMargin: 10
            spacing: 2

            Text {
                Layout.fillWidth: true
                text: label
                font.family: LetheTheme.fontMono
                font.pixelSize: 10
                font.weight: Font.DemiBold
                font.letterSpacing: 1.0
                color: LetheTheme.textMuted
                elide: Text.ElideRight
            }
            Text {
                Layout.fillWidth: true
                text: value
                font.family: LetheTheme.fontMono
                font.pixelSize: 16
                font.weight: Font.Medium
                color: LetheTheme.textPrimary
                elide: Text.ElideRight
            }
            Text {
                Layout.fillWidth: true
                text: sub
                font.family: LetheTheme.fontMono
                font.pixelSize: 11
                color: LetheTheme.textSecondary
                elide: Text.ElideRight
            }
        }
    }

    component MetaRow: RowLayout {
        property string keyLabel: ""
        property string valueText: ""

        Layout.fillWidth: true
        spacing: 8

        Text {
            Layout.preferredWidth: 104
            text: keyLabel
            font.family: LetheTheme.fontMono
            font.pixelSize: 10
            color: LetheTheme.textMuted
            elide: Text.ElideRight
        }
        Text {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: valueText
            font.family: LetheTheme.fontMono
            font.pixelSize: 12
            color: LetheTheme.textPrimary
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignRight
        }
    }

    ScrollView {
        id: overviewScroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.vertical.policy: ScrollBar.AsNeeded

        ColumnLayout {
            width: overviewScroll.availableWidth
            height: Math.max(implicitHeight, overviewScroll.availableHeight)
            spacing: 0

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.margins: 22
                spacing: 14

                // Top Connection Instrument Strip
                LethePanel {
                    Layout.fillWidth: true
                    implicitHeight: 82

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 18
                        anchors.rightMargin: 18
                        spacing: 16

                        // Status beacon with pulse while connecting/authorizing
                        Rectangle {
                            id: heroBeacon
                            Layout.preferredWidth: 10
                            Layout.preferredHeight: 10
                            radius: 5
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
                                onRunningChanged: if (!running) heroBeacon.opacity = 1.0
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 4

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 8

                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    Layout.maximumWidth: implicitWidth
                                    text: App.isConnected ? App.activeProfileName : App.selectedProfileName
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 16
                                    font.weight: Font.DemiBold
                                    color: LetheTheme.textPrimary
                                    elide: Text.ElideRight
                                }

                                LetheBadge {
                                    id: verBadge
                                    visible: App.isConnected || App.selectedProfileId.length > 0
                                    text: App.isConnected ? App.activeProfileVersion : App.selectedProfileVersion
                                    tone: App.isConnected ? "ok" : "neutral"
                                }

                                LetheBadge {
                                    id: simBadge
                                    visible: App.simulationMode
                                    text: qsTr("SIMULATION")
                                    tone: "warn"
                                }

                                Item { Layout.fillWidth: true }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 10

                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    Layout.maximumWidth: implicitWidth
                                    text: App.isConnected ? App.activeProfileEndpoint : App.selectedProfileEndpoint
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 12
                                    color: LetheTheme.textSecondary
                                    elide: Text.ElideRight
                                }
                                Text {
                                    text: "·"
                                    color: LetheTheme.textMuted
                                }
                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: App.isConnected
                                        ? qsTr("Active via %1 (%2)").arg(App.activeBackendName).arg(App.activeInterfaceName)
                                        : App.connectionStateText
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 12
                                    color: App.isConnected
                                        ? LetheTheme.signalOk
                                        : (App.connectionState === 6 ? LetheTheme.signalErr : LetheTheme.textSecondary)
                                    elide: Text.ElideRight
                                }
                            }
                        }

                        LetheButton {
                            Layout.preferredWidth: 152
                            Layout.preferredHeight: 38
                            variant: App.isConnected ? "danger" : (App.isBusy || App.elevatingDaemon ? "secondary" : "primary")
                            text: App.elevatingDaemon
                                ? qsTr("Authorizing...")
                                : (App.isConnected ? qsTr("Disconnect") : (App.isBusy ? qsTr("Cancel") : qsTr("Connect Tunnel")))
                            enabled: (App.selectedProfileId.length > 0 || App.isConnected || App.isBusy) && !App.elevatingDaemon
                            onClicked: App.toggleConnection()
                        }
                    }
                }

                // Connection Error Banner (surfaces App.lastError clearly with direct link to Logs)
                Rectangle {
                    visible: App.connectionState === 6 && App.lastError.length > 0
                    Layout.fillWidth: true
                    implicitHeight: Math.max(40, errBannerRow.implicitHeight + 14)
                    radius: LetheTheme.radiusMd
                    color: LetheTheme.signalErrBg
                    border.width: 1
                    border.color: LetheTheme.signalErrBorder

                    RowLayout {
                        id: errBannerRow
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 10
                        anchors.topMargin: 7
                        anchors.bottomMargin: 7
                        spacing: 10

                        LetheIcon { name: "alert"; size: 15; color: LetheTheme.signalErr }

                        Text {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: App.lastError
                            font.family: LetheTheme.fontSans
                            font.pixelSize: 12
                            color: LetheTheme.textPrimary
                            wrapMode: Text.WordWrap
                        }

                        LetheButton {
                            compact: true
                            variant: "secondary"
                            text: qsTr("Open Logs")
                            onClicked: page.openLogsRequested()
                        }
                    }
                }

                // Simulation Mode Warning Banner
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

                // 4-Column Tabular Telemetry Strip (static declarative cells — zero 1 Hz item recreation!)
                LethePanel {
                    Layout.fillWidth: true
                    implicitHeight: 74

                    RowLayout {
                        anchors.fill: parent
                        spacing: 0

                        MetricCell {
                            showDivider: false
                            label: qsTr("DOWNLINK")
                            value: App.rxRateText
                            sub: qsTr("Total %1").arg(App.rxTotalText)
                        }
                        MetricCell {
                            showDivider: true
                            label: qsTr("UPLINK")
                            value: App.txRateText
                            sub: qsTr("Total %1").arg(App.txTotalText)
                        }
                        MetricCell {
                            showDivider: true
                            label: qsTr("UPTIME")
                            value: App.uptimeText
                            sub: qsTr("Interface %1").arg(App.activeInterfaceName)
                        }
                        MetricCell {
                            showDivider: true
                            label: qsTr("HANDSHAKE")
                            value: App.handshakeAgeText
                            sub: qsTr("MTU %1").arg(App.isConnected ? App.activeProfileMtu : App.selectedProfileMtu)
                        }
                    }
                }

                // Live Throughput Oscilloscope
                LethePanel {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 176
                    Layout.minimumHeight: 150

                    ThroughputGraph {
                        anchors.fill: parent
                        anchors.margins: 14
                        rxData: App.rxHistory
                        txData: App.txHistory
                        maxRate: App.maxHistoryRate
                        maxRateText: App.maxHistoryRateText
                        active: App.isConnected
                    }
                }

                // Bottom Two-Column Split: Quick Switcher + Session Posture
                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 224
                    spacing: 14

                    // Left: Quick Tunnel Switcher (uses unfiltered App.allProfilesModel!)
                    LethePanel {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumWidth: 0
                        Layout.preferredWidth: 54

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 10

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 4

                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("TUNNELS")
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    font.letterSpacing: 1.0
                                    color: LetheTheme.textMuted
                                    elide: Text.ElideRight
                                }
                                LetheButton {
                                    compact: true
                                    variant: "ghost"
                                    iconName: "refresh"
                                    text: App.benchmarkRunning
                                        ? qsTr("%1/%2").arg(App.benchmarkCompleted).arg(App.benchmarkTotal)
                                        : qsTr("Ping")
                                    tooltipText: qsTr("Ping all tunnel endpoints")
                                    enabled: !App.benchmarkRunning && App.allProfilesModel.totalCount > 0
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
                                visible: App.allProfilesModel.totalCount === 0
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
                                id: quickTunnelList
                                visible: App.allProfilesModel.totalCount > 0
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                spacing: 4
                                model: App.allProfilesModel
                                ScrollBar.vertical: ScrollBar {
                                    policy: quickTunnelList.contentHeight > quickTunnelList.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                                }

                                delegate: Rectangle {
                                    required property string profileId
                                    required property string name
                                    required property string endpoint
                                    required property string versionTag
                                    required property int pingMs
                                    required property bool favorite
                                    required property bool isActive
                                    required property bool isSelected

                                    width: ListView.view.width - (quickTunnelList.contentHeight > quickTunnelList.height ? 10 : 0)
                                    height: 44
                                    radius: LetheTheme.radiusSm
                                    color: isSelected ? LetheTheme.bgSelected : (rowMa.containsMouse ? LetheTheme.bgHover : "transparent")
                                    border.width: isActive ? 1 : (isSelected ? 1 : 0)
                                    border.color: isActive ? LetheTheme.signalOkBorder : LetheTheme.borderStrong

                                    Behavior on color { ColorAnimation { duration: 90 } }

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 10
                                        anchors.rightMargin: 10
                                        spacing: 8

                                        Rectangle {
                                            Layout.preferredWidth: 7
                                            Layout.preferredHeight: 7
                                            radius: 3.5
                                            color: isActive ? LetheTheme.signalOk : LetheTheme.borderStrong
                                        }

                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            spacing: 1
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 4
                                                Text {
                                                    Layout.fillWidth: true
                                                    Layout.minimumWidth: 0
                                                    text: name
                                                    font.family: LetheTheme.fontSans
                                                    font.pixelSize: 13
                                                    font.weight: isSelected || isActive ? Font.Medium : Font.Normal
                                                    color: LetheTheme.textPrimary
                                                    elide: Text.ElideRight
                                                }
                                                LetheIcon {
                                                    visible: favorite
                                                    name: "star"
                                                    size: 11
                                                    color: LetheTheme.signalWarn
                                                }
                                            }
                                            Text {
                                                Layout.fillWidth: true
                                                text: endpoint
                                                font.family: LetheTheme.fontMono
                                                font.pixelSize: 11
                                                color: LetheTheme.textMuted
                                                elide: Text.ElideRight
                                            }
                                        }

                                        Text {
                                            visible: pingMs !== -1
                                            text: pingMs >= 0
                                                ? qsTr("%1 ms").arg(pingMs)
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

                    // Right: Session & Security Posture (static declarative rows — zero 1 Hz teardown!)
                    LethePanel {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumWidth: 0
                        Layout.preferredWidth: 46

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 10

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("SESSION & SECURITY")
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    font.letterSpacing: 1.0
                                    color: LetheTheme.textMuted
                                    elide: Text.ElideRight
                                }
                                LetheBadge {
                                    text: App.killSwitchArmed ? qsTr("GUARD ARMED") : qsTr("GUARD IDLE")
                                    tone: App.killSwitchArmed ? "ok" : "neutral"
                                }
                            }

                            MetaRow {
                                keyLabel: qsTr("TUNNEL IP")
                                valueText: App.isConnected ? App.activeProfileIp : App.selectedProfileIp
                            }
                            MetaRow {
                                keyLabel: qsTr("DNS")
                                valueText: App.isConnected ? App.activeProfileDns : App.selectedProfileDns
                            }
                            MetaRow {
                                keyLabel: qsTr("OBFUSCATION")
                                valueText: App.isConnected ? App.activeProfileObfSummary : App.selectedProfileObfSummary
                            }
                            MetaRow {
                                keyLabel: qsTr("CIPHER SUITE")
                                valueText: "Noise_IKpsk2 · ChaCha20 · BLAKE2s"
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 1
                                color: LetheTheme.borderSubtle
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text {
                                        Layout.fillWidth: true
                                        text: qsTr("Kill Switch (nftables)")
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 13
                                        color: LetheTheme.textPrimary
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: App.killSwitchStrict ? qsTr("Strict lockdown active") : qsTr("Blocks leaks while connected")
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 11
                                        color: LetheTheme.textMuted
                                        elide: Text.ElideRight
                                    }
                                }
                                LetheToggle {
                                    checked: App.killSwitchEnabled
                                    onToggled: App.killSwitchEnabled = checked
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    Text {
                                        Layout.fillWidth: true
                                        text: qsTr("Split Tunneling")
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 13
                                        color: LetheTheme.textPrimary
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: App.splitMode === 0
                                            ? qsTr("All traffic routed via tunnel")
                                            : (App.splitMode === 1
                                                ? (page.totalSplitRules === 1
                                                    ? qsTr("Include-only (1 rule)")
                                                    : qsTr("Include-only (%n rules)", "", page.totalSplitRules))
                                                : (page.totalSplitRules === 1
                                                    ? qsTr("Exclude-listed (1 rule)")
                                                    : qsTr("Exclude-listed (%n rules)", "", page.totalSplitRules)))
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 11
                                        color: LetheTheme.textMuted
                                        elide: Text.ElideRight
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
    }
}
