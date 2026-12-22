import QtQuick
import QtQuick.Layouts
import Theme
import "../Controls"

Rectangle {
    id: root
    property int initBytes: 148
    property int responseBytes: 92
    property int cookieBytes: 64
    property int transportBytes: 32
    property int maxPaddingBytes: 0
    property int recommendedMtu: 1376
    property bool hasCollision: false

    implicitHeight: col.implicitHeight + 24
    radius: LetheTheme.radiusMd
    color: LetheTheme.bgInput
    border.width: 1
    border.color: hasCollision ? LetheTheme.signalErrBorder : LetheTheme.borderSubtle

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: 12
        spacing: 10

        RowLayout {
            Layout.fillWidth: true

            Text {
                text: qsTr("WIRE PACKET ANATOMY")
                font.family: LetheTheme.fontMono
                font.pixelSize: 10
                font.weight: Font.DemiBold
                font.letterSpacing: 1.0
                color: LetheTheme.textMuted
            }

            Item { Layout.fillWidth: true }

            LetheBadge {
                text: root.hasCollision ? qsTr("SIZE COLLISION") : qsTr("REC MTU %1").arg(root.recommendedMtu)
                tone: root.hasCollision ? "err" : "ok"
            }
        }

        // 4 wire message framing bars
        Repeater {
            model: [
                { label: "INIT (148 + S1)",     base: 148, total: root.initBytes,      extra: root.initBytes - 148 },
                { label: "RESP (92 + S2)",      base: 92,  total: root.responseBytes,  extra: root.responseBytes - 92 },
                { label: "COOKIE (64 + S3)",    base: 64,  total: root.cookieBytes,    extra: root.cookieBytes - 64 },
                { label: "DATA HDR (32 + S4)",  base: 32,  total: root.transportBytes, extra: root.transportBytes - 32 }
            ]

            RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 10

                Text {
                    Layout.preferredWidth: 136
                    text: modelData.label
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 11
                    color: LetheTheme.textSecondary
                }

                Rectangle {
                    Layout.fillWidth: true
                    height: 12
                    radius: 2
                    color: LetheTheme.bgElevated
                    clip: true

                    readonly property real scaleMax: Math.max(260, root.initBytes, root.responseBytes, root.cookieBytes, root.transportBytes)

                    // Base WG header segment
                    Rectangle {
                        id: baseSeg
                        height: parent.height
                        width: Math.max(6, parent.width * (modelData.base / parent.scaleMax))
                        color: LetheTheme.borderStrong
                    }

                    // AWG junk prefix segment
                    Rectangle {
                        x: baseSeg.width
                        height: parent.height
                        width: Math.max(0, parent.width * (modelData.extra / parent.scaleMax))
                        color: root.hasCollision ? LetheTheme.signalErr : LetheTheme.signalOk
                    }
                }

                Text {
                    Layout.preferredWidth: 54
                    horizontalAlignment: Text.AlignRight
                    text: modelData.total + " B"
                    font.family: LetheTheme.fontMono
                    font.pixelSize: 11
                    font.weight: Font.Medium
                    color: root.hasCollision ? LetheTheme.signalErr : LetheTheme.textPrimary
                }
            }
        }

        Text {
            visible: root.maxPaddingBytes > 0
            text: qsTr("AWG 3.1 ContentPaddingAddition adds up to +%1 B randomized payload padding per packet.").arg(root.maxPaddingBytes)
            font.family: LetheTheme.fontSans
            font.pixelSize: 11
            color: LetheTheme.textSecondary
        }
    }
}
