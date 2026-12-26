import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Theme
import "../Controls"

Item {
    id: page
    signal pickProcessRequested()

    property string nftPreview: ""

    function refreshPreview() {
        if (page.visible) {
            nftPreview = App.previewNftablesScript()
        }
    }

    onVisibleChanged: {
        if (visible) refreshPreview()
    }

    Component.onCompleted: refreshPreview()

    FileDialog {
        id: browseAppDialog
        title: App.splitMode === 1
            ? qsTr("Select Application Executable to Route via VPN")
            : qsTr("Select Application Executable to Exclude")
        onAccepted: App.addExcludedAppUrl(selectedFile)
    }

    // Regenerate nftables preview ONLY when firewall/split/connection state actually changes while visible
    Connections {
        target: App
        function onSplitFirewallChanged() { page.refreshPreview() }
        function onConnectionStateChanged() { page.refreshPreview() }
    }

    component RuleChip: Rectangle {
        property string labelText: ""
        property real maxWidth: 260
        signal removeClicked()

        height: 26
        width: Math.min(chipRow.implicitWidth + 14, Math.max(80, maxWidth))
        radius: LetheTheme.radiusSm
        color: LetheTheme.bgElevated
        border.width: 1
        border.color: LetheTheme.borderSubtle

        RowLayout {
            id: chipRow
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 4
            spacing: 4

            Text {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: labelText
                font.family: LetheTheme.fontMono
                font.pixelSize: 11
                color: LetheTheme.textPrimary
                elide: Text.ElideMiddle
            }

            LetheButton {
                compact: true
                Layout.preferredWidth: 18
                Layout.preferredHeight: 18
                variant: "ghost"
                iconName: "close"
                text: ""
                tooltipText: qsTr("Remove")
                onClicked: removeClicked()
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: 16

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 2
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Split Tunneling & Kill Switch")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: LetheTheme.textPrimary
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Selective CIDR/domain/cgroup v2 routing paired with atomic nftables leak protection.")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 12
                    color: LetheTheme.textSecondary
                    wrapMode: Text.WordWrap
                }
            }

            LetheBadge {
                Layout.alignment: Qt.AlignTop
                text: App.killSwitchArmed ? qsTr("NFTABLES ARMED") : qsTr("FIREWALL STANDBY")
                tone: App.killSwitchArmed ? "ok" : "neutral"
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 16

            // Left: Split Tunnel Routing
            LethePanel {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: 52

                ScrollView {
                    id: splitScroll
                    anchors.fill: parent
                    anchors.margins: 14
                    clip: true
                    contentWidth: availableWidth
                    ScrollBar.vertical.policy: ScrollBar.AsNeeded

                    ColumnLayout {
                        width: splitScroll.availableWidth
                        spacing: 14

                        Text {
                            text: qsTr("ROUTING MODE")
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.0
                            color: LetheTheme.textMuted
                        }

                        LetheSegmented {
                            Layout.fillWidth: true
                            fillSegments: true
                            model: [qsTr("All Traffic"), qsTr("Include Only"), qsTr("Exclude Listed")]
                            currentIndex: App.splitMode
                            onActivated: function(idx) { App.splitMode = idx }
                        }

                        // Mode status explanation + LAN bypass toggle
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: modeHintCol.implicitHeight + 16
                            radius: LetheTheme.radiusSm
                            color: LetheTheme.bgInput
                            border.width: 1
                            border.color: App.splitMode === 0 ? LetheTheme.borderSubtle : LetheTheme.borderStrong

                            ColumnLayout {
                                id: modeHintCol
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 6

                                Text {
                                    Layout.fillWidth: true
                                    text: App.splitMode === 0
                                        ? qsTr("All system traffic goes through VPN. Adding a rule below switches to Exclude Listed automatically.")
                                        : (App.splitMode === 1
                                            ? qsTr("Only listed applications, CIDRs, and domains use VPN. Everything else goes directly.")
                                            : qsTr("All traffic uses VPN except listed applications, CIDRs, and domains."))
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 11
                                    color: LetheTheme.textSecondary
                                    wrapMode: Text.WordWrap
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Text {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        text: qsTr("Keep local network (LAN) direct")
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 12
                                        color: LetheTheme.textPrimary
                                        wrapMode: Text.WordWrap
                                    }
                                    LetheToggle {
                                        checked: App.splitBypassLan
                                        onToggled: App.splitBypassLan = checked
                                    }
                                }
                            }
                        }

                        // Permanent Split Applications (by executable path)
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Text {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: App.splitMode === 1
                                    ? qsTr("VPN-ONLY APPLICATIONS (BY EXECUTABLE PATH)")
                                    : qsTr("EXCLUDED APPLICATIONS (BY EXECUTABLE PATH)")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.letterSpacing: 0.8
                                color: LetheTheme.textMuted
                                elide: Text.ElideRight
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                LetheButton {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    compact: true
                                    variant: "primary"
                                    iconName: "search"
                                    text: qsTr("Pick Running Process")
                                    onClicked: page.pickProcessRequested()
                                }

                                LetheButton {
                                    Layout.minimumWidth: 0
                                    compact: true
                                    variant: "secondary"
                                    iconName: "upload"
                                    text: qsTr("Browse Binary")
                                    onClicked: browseAppDialog.open()
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                LetheField {
                                    id: appPathInput
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    monospace: true
                                    placeholderText: qsTr("e.g. /usr/lib/firefox/firefox")
                                    onAccepted: addAppBtn.clicked()
                                }
                                LetheButton {
                                    id: addAppBtn
                                    compact: true
                                    variant: "secondary"
                                    iconName: "plus"
                                    text: qsTr("Add")
                                    onClicked: {
                                        if (App.addExcludedApp(appPathInput.text)) {
                                            appPathInput.text = ""
                                        }
                                    }
                                }
                            }

                            Text {
                                visible: App.splitExcludedApps.length === 0
                                Layout.fillWidth: true
                                text: qsTr("No applications added yet")
                                font.family: LetheTheme.fontSans
                                font.pixelSize: 11
                                color: LetheTheme.textMuted
                            }

                            ColumnLayout {
                                visible: App.splitExcludedApps.length > 0
                                Layout.fillWidth: true
                                spacing: 4

                                Repeater {
                                    model: App.splitExcludedApps

                                    Rectangle {
                                        required property string modelData
                                        Layout.fillWidth: true
                                        height: 36
                                        radius: LetheTheme.radiusSm
                                        color: LetheTheme.bgElevated
                                        border.width: 1
                                        border.color: LetheTheme.borderSubtle

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 6
                                            spacing: 8

                                            Text {
                                                text: modelData.split("/").pop()
                                                font.family: LetheTheme.fontSans
                                                font.pixelSize: 12
                                                font.weight: Font.Medium
                                                color: LetheTheme.textPrimary
                                            }

                                            Text {
                                                Layout.fillWidth: true
                                                Layout.minimumWidth: 0
                                                text: modelData
                                                font.family: LetheTheme.fontMono
                                                font.pixelSize: 10
                                                color: LetheTheme.textMuted
                                                elide: Text.ElideMiddle
                                            }

                                            LetheButton {
                                                compact: true
                                                Layout.preferredWidth: 22
                                                Layout.preferredHeight: 22
                                                variant: "ghost"
                                                iconName: "close"
                                                text: ""
                                                tooltipText: qsTr("Remove")
                                                onClicked: App.removeExcludedApp(modelData)
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: LetheTheme.borderSubtle }

                        // CIDRs
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            RowLayout {
                                Layout.fillWidth: true
                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("IP / CIDR PREFIXES")
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 10
                                    font.letterSpacing: 0.8
                                    color: LetheTheme.textMuted
                                    elide: Text.ElideRight
                                }
                                LetheButton {
                                    visible: App.splitMode !== 1
                                    compact: true
                                    Layout.preferredHeight: 22
                                    variant: "ghost"
                                    text: qsTr("+ RFC1918 LAN")
                                    onClicked: App.addLanBypassCidrs()
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                LetheField {
                                    id: cidrInput
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    monospace: true
                                    placeholderText: qsTr("e.g. 192.168.1.0/24 or 1.1.1.1/32")
                                    onAccepted: addCidrBtn.clicked()
                                }
                                LetheButton {
                                    id: addCidrBtn
                                    compact: true
                                    variant: "secondary"
                                    iconName: "plus"
                                    text: qsTr("Add")
                                    onClicked: {
                                        if (App.addSplitCidr(cidrInput.text)) {
                                            cidrInput.text = ""
                                        }
                                    }
                                }
                            }

                            Flow {
                                id: cidrFlow
                                Layout.fillWidth: true
                                spacing: 6

                                Repeater {
                                    model: App.splitCidrs
                                    RuleChip {
                                        required property string modelData
                                        labelText: modelData
                                        maxWidth: cidrFlow.width
                                        onRemoveClicked: App.removeSplitCidr(modelData)
                                    }
                                }
                            }
                        }

                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: LetheTheme.borderSubtle }

                        // Domains
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Text {
                                Layout.fillWidth: true
                                text: qsTr("DOMAINS (RESOLVED BEFORE ACTIVATION)")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.letterSpacing: 0.8
                                color: LetheTheme.textMuted
                                elide: Text.ElideRight
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                LetheField {
                                    id: domainInput
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    monospace: true
                                    placeholderText: qsTr("e.g. local.corp.example")
                                    onAccepted: addDomainBtn.clicked()
                                }
                                LetheButton {
                                    id: addDomainBtn
                                    compact: true
                                    variant: "secondary"
                                    iconName: "plus"
                                    text: qsTr("Add")
                                    onClicked: {
                                        if (App.addSplitDomain(domainInput.text)) {
                                            domainInput.text = ""
                                        }
                                    }
                                }
                            }

                            Flow {
                                id: domainFlow
                                Layout.fillWidth: true
                                spacing: 6

                                Repeater {
                                    model: App.splitDomains
                                    RuleChip {
                                        required property string modelData
                                        labelText: modelData
                                        maxWidth: domainFlow.width
                                        onRemoveClicked: App.removeSplitDomain(modelData)
                                    }
                                }
                            }
                        }

                        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: LetheTheme.borderSubtle }

                        // Linux cgroup v2 App Split
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Text {
                                Layout.fillWidth: true
                                text: App.splitMode === 1
                                    ? qsTr("LINUX CGROUP V2 VPN-ONLY UNITS (NFTABLES MARK)")
                                    : qsTr("LINUX CGROUP V2 APP BYPASS (NFTABLES MARK)")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.letterSpacing: 0.8
                                color: LetheTheme.textMuted
                                elide: Text.ElideRight
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                LetheField {
                                    id: cgroupInput
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    monospace: true
                                    placeholderText: qsTr("e.g. user.slice/user-1000.slice/app-firefox.slice")
                                    onAccepted: addCgBtn.clicked()
                                }
                                LetheButton {
                                    id: addCgBtn
                                    compact: true
                                    variant: "secondary"
                                    iconName: "plus"
                                    text: qsTr("Add")
                                    onClicked: {
                                        if (App.addSplitAppCgroup(cgroupInput.text)) {
                                            cgroupInput.text = ""
                                        }
                                    }
                                }
                            }

                            Flow {
                                id: cgroupFlow
                                Layout.fillWidth: true
                                spacing: 6

                                Repeater {
                                    model: App.splitAppCgroups
                                    RuleChip {
                                        required property string modelData
                                        labelText: modelData
                                        maxWidth: cgroupFlow.width
                                        onRemoveClicked: App.removeSplitAppCgroup(modelData)
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Right: Kill Switch Policy & Live nftables Inspector
            LethePanel {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: 48

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 12

                    Text {
                        Layout.fillWidth: true
                        text: qsTr("KILL SWITCH & LEAK GUARD")
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.0
                        color: LetheTheme.textMuted
                    }

                    Repeater {
                        model: [
                            { title: qsTr("Enable Kill Switch"), desc: qsTr("Atomic nftables inet lethe_guard output policy drop"), prop: "killSwitchEnabled", isSub: false },
                            { title: qsTr("Strict Lockdown Mode"), desc: qsTr("Keep non-VPN traffic blocked even after disconnect"), prop: "killSwitchStrict", isSub: true },
                            { title: qsTr("Allow Local Network (LAN)"), desc: qsTr("Permit RFC1918, mDNS, and link-local addresses"), prop: "killSwitchAllowLan", isSub: true },
                            { title: qsTr("Block IPv6 Leaks"), desc: qsTr("Reject non-loopback IPv6 when tunnel is IPv4-only"), prop: "killSwitchBlockIpv6", isSub: true },
                            { title: qsTr("Enforce Tunnel DNS"), desc: qsTr("Reject port 53/853 TCP/UDP outside tunnel interface"), prop: "killSwitchBlockDns", isSub: true }
                        ]

                        RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 10
                            opacity: (modelData.isSub && !App.killSwitchEnabled) ? 0.55 : 1.0

                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 1
                                Text {
                                    Layout.fillWidth: true
                                    text: modelData.title
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 13
                                    color: LetheTheme.textPrimary
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: modelData.desc
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 11
                                    color: LetheTheme.textMuted
                                    wrapMode: Text.WordWrap
                                }
                            }

                            LetheToggle {
                                checked: Boolean(App[modelData.prop])
                                onToggled: App[modelData.prop] = checked
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: LetheTheme.borderSubtle }

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: qsTr("GENERATED NFTABLES RULESET")
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            font.letterSpacing: 0.8
                            color: LetheTheme.textMuted
                            elide: Text.ElideRight
                        }
                        LetheButton {
                            compact: true
                            Layout.preferredHeight: 22
                            variant: "ghost"
                            iconName: "copy"
                            text: qsTr("Copy")
                            onClicked: App.copyToClipboard(page.nftPreview, qsTr("Copied nftables ruleset"))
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

                        ScrollView {
                            anchors.fill: parent
                            anchors.margins: 8
                            ScrollBar.vertical.policy: ScrollBar.AsNeeded
                            TextArea {
                                readOnly: true
                                selectByMouse: true
                                text: page.nftPreview
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 11
                                color: LetheTheme.textSecondary
                                wrapMode: TextArea.WrapAtWordBoundaryOrAnywhere
                                background: null
                            }
                        }
                    }
                }
            }
        }
    }
}
