import QtQuick
import QtQuick.Controls.Basic
import Theme

AbstractButton {
    id: control

    property string variant: "secondary" // "primary" | "secondary" | "ghost" | "danger" | "signal"
    property string iconName: ""
    property bool compact: false

    implicitHeight: compact ? 28 : 34
    implicitWidth: Math.max(compact ? 64 : 84, contentRow.implicitWidth + (compact ? 20 : 28))
    hoverEnabled: true

    HoverHandler {
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    readonly property color bgColor: {
        if (!enabled) return LetheTheme.bgElevated
        if (variant === "primary") {
            return hovered ? LetheTheme.actionPrimaryHover : LetheTheme.actionPrimaryBg
        }
        if (variant === "signal") {
            return hovered ? Qt.lighter(LetheTheme.signalOk, 1.08) : LetheTheme.signalOk
        }
        if (variant === "danger") {
            return hovered ? LetheTheme.signalErr : LetheTheme.signalErrBg
        }
        if (variant === "ghost") {
            return hovered ? LetheTheme.bgHover : "transparent"
        }
        return hovered ? LetheTheme.bgHover : LetheTheme.bgElevated
    }

    readonly property color borderColor: {
        if (variant === "primary" || variant === "signal") return "transparent"
        if (variant === "danger") return LetheTheme.signalErrBorder
        if (variant === "ghost") return "transparent"
        return hovered ? LetheTheme.borderStrong : LetheTheme.borderSubtle
    }

    readonly property color fgColor: {
        if (!enabled) return LetheTheme.textMuted
        if (variant === "primary") return LetheTheme.actionPrimaryText
        if (variant === "signal") return "#FFFFFF"
        if (variant === "danger") return hovered ? "#FFFFFF" : LetheTheme.signalErr
        return LetheTheme.textPrimary
    }

    background: Rectangle {
        radius: LetheTheme.radiusMd
        color: control.bgColor
        border.width: control.borderColor === "transparent" ? 0 : 1
        border.color: control.borderColor
        opacity: control.down ? 0.88 : 1.0

        Behavior on color { ColorAnimation { duration: 110 } }
    }

    contentItem: Item {
        implicitWidth: contentRow.implicitWidth
        implicitHeight: contentRow.implicitHeight

        Row {
            id: contentRow
            anchors.centerIn: parent
            spacing: 7

            LetheIcon {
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
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
}
