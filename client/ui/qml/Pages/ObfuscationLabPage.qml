import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme
import "../Controls"
import "../Components"

Item {
    id: page

    property string loadedProfileId: ""
    property var editor: ({})
    property var validation: ({
        valid: true, versionTag: "AWG 3.1", errors: [], warnings: [],
        initBytes: 148, responseBytes: 92, cookieBytes: 64, transportBytes: 32,
        maxPaddingBytes: 0, recommendedMtu: 1376, hasCollision: false
    })
    property var cpsResults: ({})
    property var cpsSummary: ({ valid: true, bytes: 0, tokens: 0, error: "", anyFilled: false })
    property int randomizerVersion: 4 // AWG 3.1 default
    property bool dirty: false

    Timer {
        id: revalidateDebounce
        interval: 120
        repeat: false
        onTriggered: page.revalidate()
    }

    function reload(force) {
        if (App.selectedProfileId.length === 0) {
            loadedProfileId = ""
            editor = ({})
            validation = ({
                valid: true, versionTag: "WG", errors: [], warnings: [],
                initBytes: 148, responseBytes: 92, cookieBytes: 64, transportBytes: 32,
                maxPaddingBytes: 0, recommendedMtu: 1376, hasCollision: false
            })
            cpsResults = ({})
            cpsSummary = ({ valid: true, bytes: 0, tokens: 0, error: "", anyFilled: false })
            dirty = false
            return
        }
        if (!force && App.selectedProfileId === loadedProfileId && dirty) {
            return
        }
        loadedProfileId = App.selectedProfileId
        editor = App.getProfileEditorData(App.selectedProfileId)
        revalidate()
        dirty = false
    }

    function revalidate() {
        validation = App.validateEditorData(editor)
        const keys = ["i1", "i2", "i3", "i4", "i5"]
        const results = {}
        let allValid = true
        let totalBytes = 0
        let totalTokens = 0
        let firstErr = ""
        let anyFilled = false
        for (let i = 0; i < keys.length; ++i) {
            const k = keys[i]
            const expr = (editor[k] || "").trim()
            const r = App.inspectCps(expr)
            results[k] = r
            if (expr.length > 0) {
                anyFilled = true
                if (!r.valid) {
                    allValid = false
                    if (firstErr.length === 0) {
                        firstErr = k.toUpperCase() + ": " + (r.error || "")
                    }
                } else {
                    totalBytes += r.bytes
                    totalTokens += r.tokens
                }
            }
        }
        cpsResults = results
        cpsSummary = { valid: allValid, bytes: totalBytes, tokens: totalTokens, error: firstErr, anyFilled: anyFilled }
    }

    function setParam(key, val) {
        const next = Object.assign({}, editor)
        next[key] = val
        editor = next
        dirty = true
        revalidateDebounce.restart()
    }

    Component.onCompleted: reload(true)

    Connections {
        target: App
        function onSelectedProfileIdChanged() { page.reload(true) }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: 14

        // Top Bar (responsive wrapping actions so Apply never overflows on compact widths)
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
                    visible: App.selectedProfileId.length > 0
                    text: page.validation.versionTag || "WG"
                    tone: page.validation.valid ? "ok" : "err"
                }

                LetheBadge {
                    visible: page.dirty && App.selectedProfileId.length > 0
                    text: qsTr("UNSAVED")
                    tone: "warn"
                }

                Item { Layout.fillWidth: true }

                Flow {
                    Layout.maximumWidth: Math.max(240, page.width - 280)
                    spacing: 6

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
                            const res = App.saveProfileEditorData(App.selectedProfileId, page.editor)
                            if (res.ok) {
                                page.dirty = false
                                page.revalidate()
                            }
                        }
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

        // Empty state when no profile is selected
        Item {
            visible: App.selectedProfileId.length === 0
            Layout.fillWidth: true
            Layout.fillHeight: true

            ColumnLayout {
                anchors.centerIn: parent
                spacing: 10
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("No tunnel selected")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 15
                    font.weight: Font.Medium
                    color: LetheTheme.textPrimary
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Select an existing tunnel or generate an AWG 3.1 Lab sample to tune obfuscation parameters.")
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 12
                    color: LetheTheme.textSecondary
                }
                LetheButton {
                    Layout.alignment: Qt.AlignHCenter
                    variant: "primary"
                    text: qsTr("Load AWG 3.1 Sample")
                    onClicked: App.createSampleLabProfile()
                }
            }
        }

        // Scrollable Lab Workspace
        ScrollView {
            id: labScroll
            visible: App.selectedProfileId.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.vertical.policy: ScrollBar.AsNeeded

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

                // Validation Errors & Warnings Panel (always explains why top badge turned red!)
                LethePanel {
                    visible: (page.validation.errors && page.validation.errors.length > 0)
                          || (page.validation.warnings && page.validation.warnings.length > 0)
                    Layout.fillWidth: true
                    implicitHeight: labValCol.implicitHeight + 24
                    border.color: page.validation.valid ? LetheTheme.signalWarnBorder : LetheTheme.signalErrBorder

                    ColumnLayout {
                        id: labValCol
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 4

                        Repeater {
                            model: page.validation.errors || []
                            Text {
                                required property string modelData
                                Layout.fillWidth: true
                                text: qsTr("ERROR · %1").arg(modelData)
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 11
                                color: LetheTheme.signalErr
                                wrapMode: Text.WordWrap
                            }
                        }
                        Repeater {
                            model: page.validation.warnings || []
                            Text {
                                required property string modelData
                                Layout.fillWidth: true
                                text: qsTr("WARN · %1").arg(modelData)
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 11
                                color: LetheTheme.signalWarn
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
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
                        columns: labScroll.availableWidth < 680 ? 2 : 3
                        columnSpacing: 10
                        rowSpacing: 10

                        Repeater {
                            model: App.obfuscationPresets

                            Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 1
                                implicitHeight: Math.max(82, presetCardCol.implicitHeight + 20)
                                radius: LetheTheme.radiusMd
                                color: pMa.containsMouse ? LetheTheme.bgHover : LetheTheme.bgSurface
                                border.width: 1
                                border.color: pMa.containsMouse ? LetheTheme.borderStrong : LetheTheme.borderSubtle

                                Behavior on color { ColorAnimation { duration: 95 } }

                                ColumnLayout {
                                    id: presetCardCol
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    spacing: 4

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        Text {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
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
                                        maximumLineCount: 3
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
                        columns: labScroll.availableWidth < 580 ? 2 : 4
                        columnSpacing: 12
                        rowSpacing: 10

                        Text {
                            Layout.columnSpan: jpGrid.columns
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
                                Text {
                                    text: modelData.lbl
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 11
                                    color: LetheTheme.textSecondary
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                LetheField {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    monospace: true
                                    text: page.editor[modelData.k] !== undefined ? String(page.editor[modelData.k]) : ""
                                    placeholderText: modelData.k === "mtu" ? String(page.validation.recommendedMtu || 1376) : ""
                                    onTextEdited: page.setParam(modelData.k, text)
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
                        columns: labScroll.availableWidth < 580 ? 2 : 4
                        columnSpacing: 12
                        rowSpacing: 10

                        Text {
                            Layout.columnSpan: hGrid.columns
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
                                Text {
                                    text: modelData.lbl
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 11
                                    color: LetheTheme.textSecondary
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                LetheField {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    monospace: true
                                    placeholderText: qsTr("e.g. 100000-200000")
                                    text: page.editor[modelData.k] || ""
                                    onTextEdited: page.setParam(modelData.k, text)
                                }
                            }
                        }
                    }
                }

                // AWG 1.5 CPS Signatures (full I1..I5 support with per-field validation)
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
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: qsTr("CUSTOM PROTOCOL SIGNATURES (AWG 1.5 · I1–I5)")
                                font.family: LetheTheme.fontMono
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                                font.letterSpacing: 1.0
                                color: LetheTheme.textMuted
                                elide: Text.ElideRight
                            }
                            LetheBadge {
                                visible: page.cpsSummary.anyFilled
                                text: page.cpsSummary.valid
                                    ? (page.cpsSummary.tokens === 1
                                        ? qsTr("CPS VALID · %1 B · 1 tag").arg(page.cpsSummary.bytes)
                                        : qsTr("CPS VALID · %1 B · %n tags", "", page.cpsSummary.tokens).arg(page.cpsSummary.bytes))
                                    : qsTr("CPS ERROR")
                                tone: page.cpsSummary.valid ? "ok" : "err"
                            }
                        }

                        Repeater {
                            model: ["i1", "i2", "i3", "i4", "i5"]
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
                                    invalid: page.cpsResults[modelData] !== undefined && !page.cpsResults[modelData].valid
                                    onTextEdited: page.setParam(modelData, text)
                                }
                            }
                        }

                        Text {
                            visible: !page.cpsSummary.valid && (page.cpsSummary.error || "").length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: page.cpsSummary.error || ""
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
                        columns: labScroll.availableWidth < 580 ? 2 : 3
                        columnSpacing: 12
                        rowSpacing: 10

                        Text {
                            Layout.columnSpan: v3Grid.columns
                            text: qsTr("AMNEZIAWG 3.1 HEADER PROTECTION & TIMING JITTER")
                            font.family: LetheTheme.fontMono
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.0
                            color: LetheTheme.textMuted
                        }

                        ColumnLayout {
                            Layout.columnSpan: v3Grid.columns
                            Layout.fillWidth: true
                            spacing: 4
                            RowLayout {
                                Layout.fillWidth: true
                                Text {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("HeaderProtectionKey (32-byte Base64)")
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 11
                                    color: LetheTheme.textSecondary
                                    elide: Text.ElideRight
                                }
                                LetheButton {
                                    compact: true
                                    Layout.preferredHeight: 22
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
                                { k: "rekeyAfterTime",         lbl: qsTr("RekeyAfterTime (s)") },
                                { k: "rekeyTimeout",           lbl: qsTr("RekeyTimeout (s)") },
                                { k: "rejectAfterTime",        lbl: qsTr("RejectAfterTime (s)") },
                                { k: "keepaliveTimeout",       lbl: qsTr("KeepaliveTimeout (s)") },
                                { k: "maxHandshakeAttempts",   lbl: "MaxHandshakeAttempts" }
                            ]

                            ColumnLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 1
                                spacing: 4
                                Text {
                                    text: modelData.lbl
                                    font.family: LetheTheme.fontSans
                                    font.pixelSize: 11
                                    color: LetheTheme.textSecondary
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                LetheField {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    monospace: true
                                    placeholderText: qsTr("min-max")
                                    text: page.editor[modelData.k] || ""
                                    onTextEdited: page.setParam(modelData.k, text)
                                }
                            }
                        }

                        RowLayout {
                            Layout.columnSpan: v3Grid.columns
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
