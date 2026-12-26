import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Theme

Rectangle {
    id: root
    property var model: []
    property int currentIndex: 0
    property bool fillSegments: false
    signal activated(int index)

    implicitHeight: 32
    implicitWidth: row.implicitWidth + 6
    radius: LetheTheme.radiusMd
    color: LetheTheme.bgInput
    border.width: 1
    border.color: LetheTheme.borderSubtle
    clip: true

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.margins: 3
        spacing: 2

        Repeater {
            model: root.model

            AbstractButton {
                id: segBtn
                required property int index
                required property string modelData

                readonly property bool selected: root.currentIndex === index

                Layout.fillHeight: true
                Layout.fillWidth: root.fillSegments
                Layout.minimumWidth: 0
                implicitWidth: Math.max(44, segLabel.implicitWidth + 16)
                hoverEnabled: true
                text: modelData
                Accessible.name: modelData
                Accessible.checked: selected

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }

                Keys.onLeftPressed: {
                    if (index > 0) root.activated(index - 1)
                }
                Keys.onRightPressed: {
                    if (root.model && index + 1 < root.model.length) root.activated(index + 1)
                }
                onClicked: root.activated(index)

                background: Rectangle {
                    radius: LetheTheme.radiusSm
                    color: segBtn.selected
                        ? LetheTheme.bgElevated
                        : (segBtn.hovered ? LetheTheme.bgHover : "transparent")
                    border.width: segBtn.visualFocus ? 2 : (segBtn.selected ? 1 : 0)
                    border.color: segBtn.visualFocus ? LetheTheme.borderFocus : LetheTheme.borderStrong
                    Behavior on color { ColorAnimation { duration: 95 } }
                }

                contentItem: Text {
                    id: segLabel
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: segBtn.modelData
                    font.family: LetheTheme.fontSans
                    font.pixelSize: 12
                    font.weight: segBtn.selected ? Font.Medium : Font.Normal
                    color: segBtn.selected ? LetheTheme.textPrimary : LetheTheme.textSecondary
                    elide: Text.ElideRight
                }
            }
        }
    }
}
