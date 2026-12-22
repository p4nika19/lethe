import QtQuick
import QtQuick.Controls.Basic
import Theme

TextField {
    id: control

    property bool monospace: false
    property bool invalid: false

    implicitWidth: 80
    implicitHeight: 34
    leftPadding: 10
    rightPadding: 10
    topPadding: 6
    bottomPadding: 6
    selectByMouse: true

    font.family: monospace ? LetheTheme.fontMono : LetheTheme.fontSans
    font.pixelSize: monospace ? 12 : 13
    color: LetheTheme.textPrimary
    placeholderTextColor: LetheTheme.textMuted
    selectionColor: LetheTheme.bgSelected
    selectedTextColor: LetheTheme.textPrimary

    onTextChanged: {
        if (!activeFocus) {
            cursorPosition = 0
        }
    }
    Component.onCompleted: cursorPosition = 0

    background: Rectangle {
        radius: LetheTheme.radiusSm
        color: control.readOnly ? LetheTheme.bgElevated : LetheTheme.bgInput
        border.width: 1
        border.color: control.invalid
            ? LetheTheme.signalErr
            : (control.activeFocus ? LetheTheme.borderFocus : LetheTheme.borderSubtle)
    }
}
