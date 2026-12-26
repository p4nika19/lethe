import QtQuick
import QtQuick.Controls.Basic
import Theme

AbstractButton {
    id: control
    checkable: true
    hoverEnabled: true
    implicitWidth: 38
    implicitHeight: 21

    HoverHandler {
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    background: Rectangle {
        radius: 10.5
        color: {
            if (control.checked) {
                return (control.hovered && control.enabled) ? LetheTheme.signalOkHover : LetheTheme.signalOk
            }
            return (control.hovered && control.enabled) ? LetheTheme.bgHover : LetheTheme.bgElevated
        }
        border.width: control.visualFocus ? 2 : 1
        border.color: control.visualFocus
            ? LetheTheme.borderFocus
            : (control.checked ? LetheTheme.signalOk : LetheTheme.borderStrong)
        opacity: !control.enabled ? 0.45 : (control.down ? 0.88 : 1.0)

        Behavior on color { ColorAnimation { duration: 110 } }

        Rectangle {
            width: 15
            height: 15
            radius: 7.5
            anchors.verticalCenter: parent.verticalCenter
            x: control.checked ? parent.width - width - 3 : 3
            color: control.checked ? LetheTheme.toggleKnobOn : LetheTheme.textSecondary

            Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
        }
    }
}
