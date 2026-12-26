import QtQuick
import QtQuick.Controls.Basic
import Theme

AbstractButton {
    id: control

    property string variant: "secondary" // "primary" | "secondary" | "ghost" | "danger" | "signal"
    property string iconName: ""
    property bool compact: false
    property string tooltipText: ""

    readonly property bool iconOnly: control.text.length === 0 && control.iconName.length > 0

    implicitHeight: compact ? 28 : 34
    implicitWidth: iconOnly
        ? implicitHeight
        : Math.max(compact ? 56 : 78, contentRow.implicitWidth + (compact ? 18 : 26))
    hoverEnabled: true

    Accessible.name: control.text.length > 0 ? control.text : control.tooltipText
    ToolTip.visible: control.hovered && control.tooltipText.length > 0
    ToolTip.text: control.tooltipText
    ToolTip.delay: 450

    HoverHandler {
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    readonly property color bgColor: {
        if (!enabled) {
            return variant === "ghost" ? "transparent" : LetheTheme.bgElevated
        }
        if (variant === "primary") {
            return hovered ? LetheTheme.actionPrimaryHover : LetheTheme.actionPrimaryBg
        }
        if (variant === "signal") {
            return hovered ? LetheTheme.signalOkHover : LetheTheme.signalOk
        }
        if (variant === "danger") {
            return hovered ? LetheTheme.signalErrHoverBg : LetheTheme.signalErrBg
        }
        if (variant === "ghost") {
            return hovered ? LetheTheme.bgHover : "transparent"
        }
        return hovered ? LetheTheme.bgHover : LetheTheme.bgElevated
    }

    readonly property color borderColor: {
        if (control.visualFocus) return LetheTheme.borderFocus
        if (!enabled) {
            return variant === "ghost" ? "transparent" : LetheTheme.borderSubtle
        }
        if (variant === "primary" || variant === "signal") return "transparent"
        if (variant === "danger") return LetheTheme.signalErrBorder
        if (variant === "ghost") return "transparent"
        return hovered ? LetheTheme.borderStrong : LetheTheme.borderSubtle
    }

    readonly property color fgColor: {
        if (!enabled) return LetheTheme.textMuted
        if (variant === "primary") return LetheTheme.actionPrimaryText
        if (variant === "signal") return LetheTheme.signalOkText
        if (variant === "danger") return hovered ? LetheTheme.signalErrHoverText : LetheTheme.signalErr
        return LetheTheme.textPrimary
    }

    background: Rectangle {
        radius: LetheTheme.radiusMd
        color: control.bgColor
        border.width: control.visualFocus ? 2 : (control.borderColor === "transparent" ? 0 : 1)
        border.color: control.borderColor
        opacity: !control.enabled ? 0.65 : (control.down ? 0.88 : 1.0)

        Behavior on color { ColorAnimation { duration: 100 } }
    }

    contentItem: Item {
        implicitWidth: contentRow.implicitWidth
        implicitHeight: contentRow.implicitHeight
        clip: true

        Row {
            id: contentRow
            anchors.centerIn: parent
            spacing: control.iconOnly ? 0 : 6

            LetheIcon {
                id: btnIcon
                visible: control.iconName.length > 0
                name: control.iconName
                size: control.compact ? 13 : 14
                color: control.fgColor
                anchors.verticalCenter: parent.verticalCenter
            }

            Text {
                visible: control.text.length > 0
                text: control.text
                font.family: LetheTheme.fontSans
                font.pixelSize: control.compact ? 12 : 13
                font.weight: (control.variant === "primary" || control.variant === "signal") ? Font.Medium : Font.Normal
                color: control.fgColor
                elide: Text.ElideRight
                width: Math.min(
                    implicitWidth,
                    Math.max(0, control.width - (control.compact ? 16 : 22)
                                - (btnIcon.visible ? (btnIcon.implicitWidth + contentRow.spacing) : 0)))
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
}
