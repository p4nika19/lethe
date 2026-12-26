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

    readonly property real scaleMax: Math.max(260, initBytes, responseBytes, cookieBytes, transportBytes)

    implicitHeight: col.implicitHeight + 24
    radius: LetheTheme.radiusMd
    color: LetheTheme.bgInput
    border.width: 1
    border.color: hasCollision ? LetheTheme.signalErrBorder : LetheTheme.borderSubtle

    component AnatomyRow: RowLayout {
        property string labelText: ""
        property int baseBytes: 32
        property int totalBytes: 32

        Layout.fillWidth: true
        spacing: 10

        Text {
            Layout.preferredWidth: 136
            text: labelText
            font.family: LetheTheme.fontMono
            font.pixelSize: 11
            color: LetheTheme.textSecondary
            elide: Text.ElideRight
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 12
            radius: 2
            color: LetheTheme.bgElevated
            clip: true

            Rectangle {
                id: baseSeg
                height: parent.height
                width: Math.max(6, parent.width * (baseBytes / root.scaleMax))
                color: LetheTheme.borderStrong
            }

            Rectangle {
                x: baseSeg.width
                height: parent.height
                width: Math.max(0, parent.width * ((totalBytes - baseBytes) / root.scaleMax))
                color: root.hasCollision ? LetheTheme.signalErr : LetheTheme.signalOk
            }
        }

        Text {
            Layout.preferredWidth: 62
            horizontalAlignment: Text.AlignRight
            text: qsTr("%1 B").arg(totalBytes)
            font.family: LetheTheme.fontMono
            font.pixelSize: 11
            font.weight: Font.Medium
            color: root.hasCollision ? LetheTheme.signalErr : LetheTheme.textPrimary
        }
    }

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: 12
        spacing: 10

        RowLayout {
            Layout.fillWidth: true

            Text {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: qsTr("WIRE PACKET ANATOMY")
                font.family: LetheTheme.fontMono
                font.pixelSize: 10
                font.weight: Font.DemiBold
                font.letterSpacing: 1.0
                color: LetheTheme.textMuted
                elide: Text.ElideRight
            }

            LetheBadge {
                text: root.hasCollision ? qsTr("SIZE COLLISION") : qsTr("REC MTU %1").arg(root.recommendedMtu)
                tone: root.hasCollision ? "err" : "ok"
            }
        }

        // Static 4 rows (zero Repeater teardown/recreation on keystrokes!)
        AnatomyRow { labelText: qsTr("INIT (148 + S1)");     baseBytes: 148; totalBytes: root.initBytes }
        AnatomyRow { labelText: qsTr("RESP (92 + S2)");      baseBytes: 92;  totalBytes: root.responseBytes }
        AnatomyRow { labelText: qsTr("COOKIE (64 + S3)");    baseBytes: 64;  totalBytes: root.cookieBytes }
        AnatomyRow { labelText: qsTr("DATA HDR (32 + S4)");  baseBytes: 32;  totalBytes: root.transportBytes }

        Text {
            visible: root.maxPaddingBytes > 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("AWG 3.1 ContentPaddingAddition adds up to +%1 B randomized payload padding per packet.").arg(root.maxPaddingBytes)
            font.family: LetheTheme.fontSans
            font.pixelSize: 11
            color: LetheTheme.textSecondary
        }
    }
}
