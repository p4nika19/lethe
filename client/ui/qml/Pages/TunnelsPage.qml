import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "../Controls"

Item {
    id: page
    signal importRequested()
    signal exportRequested(string profileId)
    signal openObfuscationRequested()

    property var editor: ({})
    property var validation: ({ valid: true, errors: [], warnings: [], versionTag: "WG", recommendedMtu: 1376 })
    property bool dirty: false

    function loadSelected() {
        if (App.selectedProfileId.length === 0) {
            editor = ({})
            dirty = false
            return
        }
        editor = App.getProfileEditorData(App.selectedProfileId)
        validation = App.validateEditorData(editor)
        dirty = false
    }

    function updateField(key, val) {
        var next = Object.assign({}, editor)
        next[key] = val
        editor = next
        dirty = true
        validation = App.validateEditorData(editor)
    }

    Component.onCompleted: loadSelected()

    Connections {
        target: App
        function onSelectedProfileChanged() { page.loadSelected() }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // Left Profile List Column
        Rectangle {
            Layout.preferredWidth: 320
            Layout.fillHeight: true
            color: LetheTheme.bgCanvas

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
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Tunnels")
                        font.family: LetheTheme.fontSans
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        color: LetheTheme.textPrimary
                    }
                    LetheButton {
                        compact: true
                        variant: "primary"
                        iconName: "plus"
                        text: qsTr("Add")
                        onClicked: page.importRequested()
                    }
                }

                LetheField {
                    Layout.fillWidth: true
                    placeholderText: qsTr("Filter name, host, group, AWG...")
                    text: App.profileModel.searchQuery
                    onTextChanged: App.profileModel.searchQuery = text
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6

                    LetheButton {
                        compact: true
                        variant: App.profileModel.favoritesOnly ? "primary" : "secondary"
                        iconName: "star"
                        text: qsTr("Starred")
                        onClicked: App.profileModel.favoritesOnly = !App.profileModel.favoritesOnly
                    }
                    LetheButton {
                        compact: true
                        variant: "secondary"
                        text: qsTr("Fastest")
                        enabled: App.profileModel.totalCount > 0
                        onClicked: App.sortOrPingFastest()
                    }
                    LetheButton {
                        compact: true
                        variant: "secondary"
                        iconName: "refresh"
                        text: App.benchmarkRunning
                            ? (App.benchmarkCompleted + "/" + App.benchmarkTotal)
                            : qsTr("Ping")
                        enabled: !App.benchmarkRunning && App.profileModel.totalCount > 0
                        onClicked: App.benchmarkProfiles()
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: App.profileModel.count + "/" + App.profileModel.totalCount
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 11
                        color: LetheTheme.textMuted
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
                        required property string group
                        required property string versionTag
                        required property bool favorite
                        required property bool failover
                        required property int pingMs
                        required property bool isActive
                        required property bool isSelected

                        width: ListView.view.width
                        height: 58
                        radius: LetheTheme.radiusSm
                        color: isSelected ? LetheTheme.bgSelected : (ma.containsMouse ? LetheTheme.bgHover : LetheTheme.bgSurface)
                        border.width: 1
                        border.color: isActive ? LetheTheme.signalOkBorder : (isSelected ? LetheTheme.borderStrong : LetheTheme.borderSubtle)

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 9
                            spacing: 3

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                Rectangle {
                                    width: 6
                                    height: 6
                                    radius: 3
                                    color: isActive ? LetheTheme.signalOk : LetheTheme.textMuted
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: name
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 13
                                    font.weight: Font.Medium
                                    color: LetheTheme.textPrimary
                                    elide: Text.ElideRight
                                }

                                LetheBadge {
                                    text: versionTag
                                    tone: isActive ? "ok" : "neutral"
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                Text {
                                    Layout.fillWidth: true
                                    text: endpoint + " · " + group
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 10
                                    color: LetheTheme.textMuted
                                    elide: Text.ElideRight
                                }

                                Text {
                                    visible: pingMs !== -1
                                    text: pingMs >= 0
                                        ? (pingMs + " ms")
                                        : (pingMs === -3 ? "..." : qsTr("Timeout"))
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 10
                                    color: pingMs === -3
                                        ? LetheTheme.textMuted
                                        : (pingMs === -2
                                            ? LetheTheme.signalErr
                                            : (pingMs < 80 ? LetheTheme.signalOk : (pingMs < 180 ? LetheTheme.signalWarn : LetheTheme.signalErr)))
                                }
                            }
                        }

                        MouseArea {
                            id: ma
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: App.selectProfile(profileId)
                        }
                    }
                }
            }
        }

        // Right Detail & Editor Pane
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Empty selection
            ColumnLayout {
                visible: App.selectedProfileId.length === 0
                anchors.centerIn: parent
                spacing: 10
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Select or import a tunnel to inspect")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 14
                    color: LetheTheme.textSecondary
                }
                LetheButton {
                    Layout.alignment: Qt.AlignHCenter
                    variant: "primary"
                    iconName: "plus"
                    text: qsTr("Import Configuration")
                    onClicked: page.importRequested()
                }
            }

            ColumnLayout {
                visible: App.selectedProfileId.length > 0
                anchors.fill: parent
                anchors.margins: 20
                spacing: 14

                // Header Toolbar
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: page.editor.name || qsTr("Tunnel")
                            font.family: LetheTheme.fontSans
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                            color: LetheTheme.textPrimary
                            elide: Text.ElideRight
                        }

                        LetheBadge {
                            visible: App.selectedProfilePingMs !== -1
                            text: App.selectedProfilePingMs >= 0
                                ? (App.selectedProfilePingMs + " ms")
                                : (App.selectedProfilePingMs === -3 ? "..." : qsTr("Timeout"))
                            tone: App.selectedProfilePingMs === -3
                                ? "neutral"
                                : (App.selectedProfilePingMs === -2
                                    ? "err"
                                    : (App.selectedProfilePingMs < 80 ? "ok" : (App.selectedProfilePingMs < 180 ? "warn" : "err")))
                        }

                        LetheBadge {
                            text: page.validation.versionTag || "WG"
                            tone: page.validation.valid ? "ok" : "err"
                        }

                        LetheBadge {
                            visible: page.dirty
                            text: qsTr("UNSAVED")
                            tone: "warn"
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        text: page.validation.valid
                            ? qsTr("Configuration passes all AmneziaWG protocol checks")
                            : ((page.validation.errors && page.validation.errors.length > 0) ? page.validation.errors[0] : qsTr("Invalid config"))
                        font.family: LetheTheme.fontSans
                        font.pixelSize: 12
                        color: page.validation.valid ? LetheTheme.textSecondary : LetheTheme.signalErr
                        elide: Text.ElideRight
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        LetheButton {
                            compact: true
                            variant: "secondary"
                            iconName: "refresh"
                            text: App.selectedProfilePingMs === -3 ? qsTr("Pinging...") : qsTr("Ping")
                            enabled: App.selectedProfileId.length > 0 && App.selectedProfilePingMs !== -3
                            onClicked: App.probeSingleProfile(App.selectedProfileId)
                        }
                        LetheButton {
                            compact: true
                            variant: "secondary"
                            iconName: "star"
                            text: qsTr("Star")
                            onClicked: App.toggleFavorite(App.selectedProfileId)
                        }
                        LetheButton {
                            compact: true
                            variant: "secondary"
                            iconName: "qr"
                            text: qsTr("Export")
                            onClicked: page.exportRequested(App.selectedProfileId)
                        }
                        LetheButton {
                            compact: true
                            variant: "secondary"
                            text: qsTr("Clone")
                            onClicked: App.duplicateProfile(App.selectedProfileId)
                        }
                        Item { Layout.fillWidth: true }
                        LetheButton {
                            compact: true
                            variant: "danger"
                            iconName: "trash"
                            text: ""
                            implicitWidth: 32
                            onClicked: App.deleteProfile(App.selectedProfileId)
                        }
                        LetheButton {
                            compact: true
                            variant: "primary"
                            iconName: "check"
                            text: qsTr("Save")
                            enabled: page.dirty
                            onClicked: {
                                App.saveProfileEditorData(App.selectedProfileId, page.editor)
                                page.dirty = false
                            }
                        }
                    }
                }

                ScrollView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    contentWidth: availableWidth

                    ColumnLayout {
                        width: parent.width
                        spacing: 14

                        // Interface section
                        LethePanel {
                            Layout.fillWidth: true
                            implicitHeight: ifaceGrid.implicitHeight + 28

                            GridLayout {
                                id: ifaceGrid
                                anchors.fill: parent
                                anchors.margins: 14
                                columns: 2
                                columnSpacing: 14
                                rowSpacing: 10

                                Text {
                                    Layout.columnSpan: 2
                                    text: qsTr("INTERFACE & IDENTITY")
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    font.letterSpacing: 1.0
                                    color: LetheTheme.textMuted
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: qsTr("Profile Name"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheField {
                                        Layout.fillWidth: true
                                        text: page.editor.name || ""
                                        onTextEdited: page.updateField("name", text)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: qsTr("Group"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheField {
                                        Layout.fillWidth: true
                                        text: page.editor.group || ""
                                        onTextEdited: page.updateField("group", text)
                                    }
                                }

                                ColumnLayout {
                                    Layout.columnSpan: 2
                                    Layout.fillWidth: true
                                    spacing: 4
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Text { text: qsTr("PrivateKey (X25519 Base64)"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                        Item { Layout.fillWidth: true }
                                        LetheButton {
                                            compact: true
                                            implicitHeight: 22
                                            variant: "ghost"
                                            iconName: "key"
                                            text: qsTr("Generate Keypair")
                                            onClicked: {
                                                var kp = App.generateKeyPair()
                                                if (kp.ok) {
                                                    page.updateField("privateKey", kp.privateKey)
                                                    page.updateField("derivedPublicKey", kp.publicKey)
                                                }
                                            }
                                        }
                                    }
                                    LetheField {
                                        Layout.fillWidth: true
                                        monospace: true
                                        text: page.editor.privateKey || ""
                                        onTextEdited: page.updateField("privateKey", text)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: qsTr("Address (CIDR)"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheField {
                                        Layout.fillWidth: true
                                        monospace: true
                                        text: page.editor.addresses || ""
                                        placeholderText: "10.8.1.2/32"
                                        onTextEdited: page.updateField("addresses", text)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: qsTr("DNS Servers"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheField {
                                        Layout.fillWidth: true
                                        monospace: true
                                        text: page.editor.dns || ""
                                        placeholderText: "1.1.1.1, 9.9.9.9"
                                        onTextEdited: page.updateField("dns", text)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Text { text: "MTU"; font.pixelSize: 12; color: LetheTheme.textSecondary }
                                        Item { Layout.fillWidth: true }
                                        Text {
                                            text: qsTr("Rec: %1").arg(page.validation.recommendedMtu || 1376)
                                            font.family: LetheTheme.fontMono
                                            font.pixelSize: 10
                                            color: LetheTheme.signalOk
                                        }
                                    }
                                    LetheField {
                                        Layout.fillWidth: true
                                        monospace: true
                                        text: String(page.editor.mtu || 1376)
                                        onTextEdited: page.updateField("mtu", parseInt(text) || 1376)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: qsTr("Obfuscation Layer"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheButton {
                                        Layout.fillWidth: true
                                        variant: "secondary"
                                        iconName: "obfuscation"
                                        text: qsTr("Edit AWG Parameters in Lab")
                                        onClicked: page.openObfuscationRequested()
                                    }
                                }
                            }
                        }

                        // Peer section
                        LethePanel {
                            Layout.fillWidth: true
                            implicitHeight: peerGrid.implicitHeight + 28

                            GridLayout {
                                id: peerGrid
                                anchors.fill: parent
                                anchors.margins: 14
                                columns: 2
                                columnSpacing: 14
                                rowSpacing: 10

                                Text {
                                    Layout.columnSpan: 2
                                    text: qsTr("PEER ENDPOINT")
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    font.letterSpacing: 1.0
                                    color: LetheTheme.textMuted
                                }

                                ColumnLayout {
                                    Layout.columnSpan: 2
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: qsTr("Server PublicKey"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheField {
                                        Layout.fillWidth: true
                                        monospace: true
                                        text: page.editor.publicKey || ""
                                        onTextEdited: page.updateField("publicKey", text)
                                    }
                                }

                                ColumnLayout {
                                    Layout.columnSpan: 2
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: qsTr("PresharedKey (optional)"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheField {
                                        Layout.fillWidth: true
                                        monospace: true
                                        text: page.editor.presharedKey || ""
                                        placeholderText: qsTr("Optional 32-byte Base64 PSK")
                                        onTextEdited: page.updateField("presharedKey", text)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: qsTr("Endpoint Host / IP"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheField {
                                        Layout.fillWidth: true
                                        monospace: true
                                        text: page.editor.endpointHost || ""
                                        onTextEdited: page.updateField("endpointHost", text)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: qsTr("UDP Port"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheField {
                                        Layout.fillWidth: true
                                        monospace: true
                                        text: String(page.editor.endpointPort || 55424)
                                        onTextEdited: page.updateField("endpointPort", parseInt(text) || 0)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: "AllowedIPs"; font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheField {
                                        Layout.fillWidth: true
                                        monospace: true
                                        text: page.editor.allowedIps || "0.0.0.0/0, ::/0"
                                        onTextEdited: page.updateField("allowedIps", text)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Text { text: qsTr("PersistentKeepalive (sec or min-max)"); font.pixelSize: 12; color: LetheTheme.textSecondary }
                                    LetheField {
                                        Layout.fillWidth: true
                                        monospace: true
                                        text: page.editor.persistentKeepalive || ""
                                        placeholderText: qsTr("25 or 25-35")
                                        onTextEdited: page.updateField("persistentKeepalive", text)
                                    }
                                }
                            }
                        }

                        // Validation issues panel if any warnings/errors
                        LethePanel {
                            visible: (page.validation.errors && page.validation.errors.length > 0)
                                  || (page.validation.warnings && page.validation.warnings.length > 0)
                            Layout.fillWidth: true
                            implicitHeight: valCol.implicitHeight + 24
                            border.color: page.validation.valid ? LetheTheme.signalWarnBorder : LetheTheme.signalErrBorder

                            ColumnLayout {
                                id: valCol
                                anchors.fill: parent
                                anchors.margins: 12
                                spacing: 4

                                Repeater {
                                    model: page.validation.errors || []
                                    Text {
                                        required property string modelData
                                        text: "ERROR · " + modelData
                                        font.family: LetheTheme.fontMono
                                        font.pixelSize: 11
                                        color: LetheTheme.signalErr
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                }
                                Repeater {
                                    model: page.validation.warnings || []
                                    Text {
                                        required property string modelData
                                        text: "WARN · " + modelData
                                        font.family: LetheTheme.fontMono
                                        font.pixelSize: 11
                                        color: LetheTheme.signalWarn
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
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
