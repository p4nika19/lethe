import QtQuick
import Theme

Rectangle {
    id: badge
    property string text: ""
    property string tone: "neutral" // "neutral" | "ok" | "warn" | "err"
    property bool monospace: true

    implicitWidth: lbl.implicitWidth + 14
    implicitHeight: 22
    radius: LetheTheme.radiusSm
    border.width: 1
    clip: true

    color: {
        if (tone === "ok") return LetheTheme.signalOkBg
        if (tone === "warn") return LetheTheme.signalWarnBg
        if (tone === "err") return LetheTheme.signalErrBg
        return LetheTheme.bgElevated
    }

    border.color: {
        if (tone === "ok") return LetheTheme.signalOkBorder
        if (tone === "warn") return LetheTheme.signalWarnBorder
        if (tone === "err") return LetheTheme.signalErrBorder
        return LetheTheme.borderSubtle
    }

    Text {
        id: lbl
        anchors.centerIn: parent
        text: badge.text
        font.family: badge.monospace ? LetheTheme.fontMono : LetheTheme.fontSans
        font.pixelSize: 11
        font.weight: Font.Medium
        color: {
            if (badge.tone === "ok") return LetheTheme.signalOk
            if (badge.tone === "warn") return LetheTheme.signalWarn
            if (badge.tone === "err") return LetheTheme.signalErr
            return LetheTheme.textSecondary
        }
    }
}
