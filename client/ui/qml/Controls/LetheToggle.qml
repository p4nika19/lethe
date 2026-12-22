import QtQuick
import QtQuick.Controls.Basic
import Theme

AbstractButton {
    id: control
    checkable: true
    implicitWidth: 38
    implicitHeight: 21

    HoverHandler {
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    background: Rectangle {
        radius: 10.5
        color: control.checked ? LetheTheme.signalOk : LetheTheme.bgElevated
        border.width: 1
        border.color: control.checked ? LetheTheme.signalOk : LetheTheme.borderStrong
        opacity: control.enabled ? 1.0 : 0.45

        Behavior on color { ColorAnimation { duration: 120 } }

        Rectangle {
            width: 15
            height: 15
            radius: 7.5
            y: 3
            x: control.checked ? parent.width - width - 3 : 3
            color: control.checked ? "#FFFFFF" : LetheTheme.textSecondary

            Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
        }
    }
}
