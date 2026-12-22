import QtQuick
import Theme

Rectangle {
    id: root
    property var model: []
    property int currentIndex: 0
    signal activated(int index)

    implicitHeight: 32
    implicitWidth: row.implicitWidth + 6
    radius: LetheTheme.radiusMd
    color: LetheTheme.bgInput
    border.width: 1
    border.color: LetheTheme.borderSubtle

    Row {
        id: row
        anchors.fill: parent
        anchors.margins: 3
        spacing: 2

        Repeater {
            model: root.model

            Rectangle {
                required property int index
                required property string modelData

                height: parent.height
                width: Math.max(44, label.implicitWidth + 18)
                radius: LetheTheme.radiusSm
                color: root.currentIndex === index ? LetheTheme.bgElevated : (ma.containsMouse ? LetheTheme.bgHover : "transparent")
                border.width: root.currentIndex === index ? 1 : 0
                border.color: LetheTheme.borderStrong

                Text {
                    id: label
                    anchors.centerIn: parent
                    text: modelData
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 12
                    font.weight: root.currentIndex === index ? Font.Medium : Font.Normal
                    color: root.currentIndex === index ? LetheTheme.textPrimary : LetheTheme.textSecondary
                }

                MouseArea {
                    id: ma
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        root.activated(index)
                    }
                }
            }
        }
    }
}
