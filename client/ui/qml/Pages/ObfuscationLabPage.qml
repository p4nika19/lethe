import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "../Controls"
import "../Components"

Item {
    id: page

    property var editor: ({})
    property var validation: ({
        valid: true, versionTag: "AWG 3.1", errors: [], warnings: [],
        initBytes: 148, responseBytes: 92, cookieBytes: 64, transportBytes: 32,
        maxPaddingBytes: 0, recommendedMtu: 1376, hasCollision: false
    })
    property var cpsInfo: ({ valid: true, bytes: 0, tokens: 0, error: "" })
    property int randomizerVersion: 4 // AWG 3.1 default
    property bool dirty: false

    function reload() {
        if (App.selectedProfileId.length === 0) {
            editor = ({})
            return
        }
        editor = App.getProfileEditorData(App.selectedProfileId)
        revalidate()
        dirty = false
    }

    function revalidate() {
        validation = App.validateEditorData(editor)
        cpsInfo = App.inspectCps(editor.i1 || "")
    }

    function setParam(key, val) {
        var next = Object.assign({}, editor)
        next[key] = val
        editor = next
        dirty = true
        revalidate()
    }

    Component.onCompleted: reload()

    Connections {
        target: App
        function onSelectedProfileChanged() { page.reload() }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: 14

        // Top Bar
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Text {
                    text: qsTr("Obfuscation Lab")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: LetheTheme.textPrimary
                }

                LetheBadge {
                    text: page.validation.versionTag || "WG"
                    tone: page.validation.valid ? "ok" : "err"
                }

                Item { Layout.fillWidth: true }

                LetheSegmented {
                    model: ["1.0", "1.5", "2.0", "3.1"]
                    currentIndex: Math.max(0, page.randomizerVersion - 1)
                    onActivated: function(idx) { page.randomizerVersion = idx + 1 }
                }

                LetheButton {
                    compact: true
                    variant: "secondary"
                    iconName: "refresh"
                    text: qsTr("Randomize")
                    enabled: App.selectedProfileId.length > 0
                    onClicked: {
                        page.editor = App.randomizeEditorObfuscation(page.randomizerVersion, page.editor)
                        page.dirty = true
                        page.revalidate()
                    }
                }

                LetheButton {
                    compact: true
                    variant: "primary"
                    iconName: "check"
                    text: qsTr("Apply")
                    enabled: App.selectedProfileId.length > 0 && page.dirty
                    onClicked: {
                        App.saveProfileEditorData(App.selectedProfileId, page.editor)
                        page.dirty = false
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                text: App.selectedProfileId.length > 0
                    ? qsTr("Target profile: %1 · Live AmneziaWG 1.0 / 1.5 / 2.0 / 3.1 parameter tuning").arg(App.selectedProfileName)
                    : qsTr("Select or create a tunnel profile to configure AmneziaWG obfuscation")
                font.family: LetheTheme.fontSans
                font.pixelSize: 12
                color: LetheTheme.textSecondary
                elide: Text.ElideRight
            }
        }

        // Scrollable Lab Workspace
        ScrollView {
            id: labScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth

            ColumnLayout {
                width: labScroll.availableWidth
                spacing: 14

                // Live Wire Packet Anatomy Bar
                PacketAnatomyBar {
                    Layout.fillWidth: true
                    initBytes: page.validation.initBytes || 148
                    responseBytes: page.validation.responseBytes || 92
                    cookieBytes: page.validation.cookieBytes || 64
                    transportBytes: page.validation.transportBytes || 32
                    maxPaddingBytes: page.validation.maxPaddingBytes || 0
                    recommendedMtu: page.validation.recommendedMtu || 1376
                    hasCollision: page.validation.hasCollision || false
                }

                // Curated DPI Presets
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6

                    Text {
                        text: qsTr("CURATED PRESETS")
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.0
                        color: LetheTheme.textMuted
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 3
                        columnSpacing: 10
                        rowSpacing: 10

                        Repeater {
                            model: App.obfuscationPresets

                            Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 1
                                implicitHeight: 74
                                radius: LetheTheme.radiusMd
                                color: pMa.containsMouse ? LetheTheme.bgHover : LetheTheme.bgSurface
                                border.width: 1
                                border.color: pMa.containsMouse ? LetheTheme.borderStrong : LetheTheme.borderSubtle

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    spacing: 4

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Text {
                                            Layout.fillWidth: true
                                            text: modelData.name
                                            font.family: LetheTheme.fontSans
                                            font.pixelSize: 12
                                            font.weight: Font.Medium
                                            color: LetheTheme.textPrimary
                                            elide: Text.ElideRight
                                        }
                                        LetheBadge {
                                            text: modelData.versionTag
                                        }
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.summary
                                        font.family: LetheTheme.fontSans
                                        font.pixelSize: 11
                                        color: LetheTheme.textSecondary
                                        wrapMode: Text.WordWrap
                                        maximumLineCount: 2
                                        elide: Text.ElideRight
                                    }
                                }

                                MouseArea {
                                    id: pMa
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        if (App.selectedProfileId.length === 0) return
                                        page.editor = App.applyPresetToEditor(modelData.id, page.editor)
                                        page.dirty = true
                                        page.revalidate()
                                        App.showToast(qsTr("Applied preset: %1").arg(modelData.name))
                                    }
                                }
                            }
                        }
                    }
                }

                // Junk & Framing Parameters (AWG 1.0 / 2.0)
                LethePanel {
                    Layout.fillWidth: true
                    implicitHeight: jpGrid.implicitHeight + 28

                    GridLayout {
                        id: jpGrid
                        anchors.fill: parent
                        anchors.margins: 14
                        columns: 4
                        columnSpacing: 12
                        rowSpacing: 10

                        Text {
                            Layout.columnSpan: 4
                            text: qsTr("JUNK PACKETS & HEADER PADDING (AWG 1.0 / 2.0)")
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.0
                            color: LetheTheme.textMuted
                        }

                        Repeater {
                            model: [
                                { k: "jc",   lbl: qsTr("Jc (count)") },
                                { k: "jmin", lbl: qsTr("Jmin (bytes)") },
                                { k: "jmax", lbl: qsTr("Jmax (bytes)") },
                                { k: "s1",   lbl: qsTr("S1 (Init pad)") },
                                { k: "s2",   lbl: qsTr("S2 (Resp pad)") },
                                { k: "s3",   lbl: qsTr("S3 (Cookie · v2)") },
                                { k: "s4",   lbl: qsTr("S4 (Data · v2)") },
                                { k: "mtu",  lbl: qsTr("Interface MTU") }
                            ]

                            ColumnLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 1
                                spacing: 4
                                Text { text: modelData.lbl; font.pixelSize: 11; color: LetheTheme.textSecondary; elide: Text.ElideRight; Layout.fillWidth: true }
                                LetheField {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    monospace: true
                                    text: page.editor[modelData.k] !== undefined ? String(page.editor[modelData.k]) : ""
                                    onTextEdited: page.setParam(modelData.k, modelData.k === "mtu" ? (parseInt(text) || 1376) : text)
                                }
                            }
                        }
                    }
                }

                // Magic Headers H1..H4
                LethePanel {
                    Layout.fillWidth: true
                    implicitHeight: hGrid.implicitHeight + 28

                    GridLayout {
                        id: hGrid
                        anchors.fill: parent
                        anchors.margins: 14
                        columns: 4
                        columnSpacing: 12
                        rowSpacing: 10

                        Text {
                            Layout.columnSpan: 4
                            text: qsTr("MAGIC HEADERS (UINT32 SCALAR OR AWG 2.0 MIN-MAX RANGE)")
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.0
                            color: LetheTheme.textMuted
                        }

                        Repeater {
                            model: [
                                { k: "h1", lbl: qsTr("H1 (Init)") },
                                { k: "h2", lbl: qsTr("H2 (Response)") },
                                { k: "h3", lbl: qsTr("H3 (Cookie)") },
                                { k: "h4", lbl: qsTr("H4 (Transport)") }
                            ]

                            ColumnLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 1
                                spacing: 4
                                Text { text: modelData.lbl; font.pixelSize: 11; color: LetheTheme.textSecondary; elide: Text.ElideRight; Layout.fillWidth: true }
                                LetheField {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    monospace: true
                                    placeholderText: "e.g. 100000-200000"
                                    text: page.editor[modelData.k] || ""
                                    onTextEdited: page.setParam(modelData.k, text)
                                }
                            }
                        }
                    }
                }

                // AWG 1.5 CPS Signatures
                LethePanel {
                    Layout.fillWidth: true
                    implicitHeight: cpsCol.implicitHeight + 28

                    ColumnLayout {
                        id: cpsCol
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 10

                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                text: qsTr("CUSTOM PROTOCOL SIGNATURES (AWG 1.5 · I1–I5)")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                                font.letterSpacing: 1.0
                                color: LetheTheme.textMuted
                            }
                            Item { Layout.fillWidth: true }
                            LetheBadge {
                                visible: (page.editor.i1 || "").length > 0
                                text: page.cpsInfo.valid
                                    ? qsTr("I1 VALID · %1 B · %2 TAGS").arg(page.cpsInfo.bytes).arg(page.cpsInfo.tokens)
                                    : qsTr("I1 ERROR")
                                tone: page.cpsInfo.valid ? "ok" : "err"
                            }
                        }

                        Repeater {
                            model: ["i1", "i2", "i3"]
                            RowLayout {
                                required property string modelData
                                Layout.fillWidth: true
                                spacing: 10
                                Text {
                                    Layout.preferredWidth: 26
                                    text: modelData.toUpperCase()
                                    font.family: LetheTheme.fontMono
                                    font.pixelSize: 12
                                    color: LetheTheme.textSecondary
                                }
                                LetheField {
                                    Layout.fillWidth: true
                                    monospace: true
                                    placeholderText: "<b 0xc70000000108><r 8><t><r 64>"
                                    text: page.editor[modelData] || ""
                                    invalid: modelData === "i1" && !page.cpsInfo.valid
                                    onTextEdited: page.setParam(modelData, text)
                                }
                            }
                        }

                        Text {
                            visible: !page.cpsInfo.valid && (page.cpsInfo.error || "").length > 0
                            text: page.cpsInfo.error || ""
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 11
                            color: LetheTheme.signalErr
                        }
                    }
                }

                // AWG 3.1 Extensions
                LethePanel {
                    Layout.fillWidth: true
                    implicitHeight: v3Grid.implicitHeight + 28

                    GridLayout {
                        id: v3Grid
                        anchors.fill: parent
                        anchors.margins: 14
                        columns: 3
                        columnSpacing: 12
                        rowSpacing: 10

                        Text {
                            Layout.columnSpan: 3
                            text: qsTr("AMNEZIAWG 3.1 HEADER PROTECTION & TIMING JITTER")
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.0
                            color: LetheTheme.textMuted
                        }

                        ColumnLayout {
                            Layout.columnSpan: 3
                            Layout.fillWidth: true
                            spacing: 4
                            RowLayout {
                                Layout.fillWidth: true
                                Text { text: qsTr("HeaderProtectionKey (32-byte Base64)"); font.pixelSize: 11; color: LetheTheme.textSecondary }
                                Item { Layout.fillWidth: true }
                                LetheButton {
                                    compact: true
                                    implicitHeight: 22
                                    variant: "ghost"
                                    iconName: "key"
                                    text: qsTr("Generate Key")
                                    onClicked: page.setParam("headerProtectionKey", App.generateRandomKey32())
                                }
                            }
                            LetheField {
                                Layout.fillWidth: true
                                monospace: true
                                text: page.editor.headerProtectionKey || ""
                                placeholderText: qsTr("Leave empty to disable v3.1 header protection")
                                onTextEdited: page.setParam("headerProtectionKey", text)
                            }
                        }

                        Repeater {
                            model: [
                                { k: "contentPaddingAddition", lbl: "ContentPaddingAddition" },
                                { k: "rekeyAfterTime",         lbl: "RekeyAfterTime (s)" },
                                { k: "rekeyTimeout",           lbl: "RekeyTimeout (s)" },
                                { k: "rejectAfterTime",        lbl: "RejectAfterTime (s)" },
                                { k: "keepaliveTimeout",       lbl: "KeepaliveTimeout (s)" },
                                { k: "maxHandshakeAttempts",   lbl: "MaxHandshakeAttempts" }
                            ]

                            ColumnLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 1
                                spacing: 4
                                Text { text: modelData.lbl; font.pixelSize: 11; color: LetheTheme.textSecondary; elide: Text.ElideRight; Layout.fillWidth: true }
                                LetheField {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    monospace: true
                                    placeholderText: "min-max"
                                    text: page.editor[modelData.k] || ""
                                    onTextEdited: page.setParam(modelData.k, text)
                                }
                            }
                        }

                        RowLayout {
                            Layout.columnSpan: 3
                            spacing: 24
                            Row {
                                spacing: 10
                                LetheToggle {
                                    checked: Boolean(page.editor.randomTrailers)
                                    onToggled: page.setParam("randomTrailers", checked)
                                }
                                Text {
                                    text: "RandomTrailers"
                                    anchors.verticalCenter: parent.verticalCenter
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 13
                                    color: LetheTheme.textPrimary
                                }
                            }
                            Row {
                                spacing: 10
                                LetheToggle {
                                    checked: Boolean(page.editor.disableCookies)
                                    onToggled: page.setParam("disableCookies", checked)
                                }
                                Text {
                                    text: "DisableCookies"
                                    anchors.verticalCenter: parent.verticalCenter
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 13
                                    color: LetheTheme.textPrimary
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
