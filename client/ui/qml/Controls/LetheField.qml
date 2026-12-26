import QtQuick
import QtQuick.Controls.Basic
import Theme

TextField {
    id: control

    property bool monospace: false
    property bool invalid: false
    property bool passwordToggle: false
    property bool passwordVisible: false

    implicitWidth: 80
    implicitHeight: 34
    leftPadding: 10
    rightPadding: passwordToggle ? 32 : 10
    topPadding: 6
    bottomPadding: 6
    selectByMouse: true
    echoMode: passwordToggle ? (passwordVisible ? TextInput.Normal : TextInput.Password) : TextInput.Normal

    font.family: monospace ? LetheTheme.fontMono : LetheTheme.fontSans
    font.pixelSize: monospace ? 12 : 13
    color: control.enabled ? LetheTheme.textPrimary : LetheTheme.textMuted
    // Hide Basic's default AutoText placeholder (which strips <b ...> CPS tags as HTML) and render PlainText below
    placeholderTextColor: "transparent"
    selectionColor: LetheTheme.bgSelected
    selectedTextColor: LetheTheme.textPrimary

    onTextChanged: {
        if (!activeFocus) {
            cursorPosition = 0
        }
    }
    Component.onCompleted: cursorPosition = 0

    Text {
        visible: control.length === 0 && !control.preeditText && control.placeholderText.length > 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: control.leftPadding
        anchors.rightMargin: control.rightPadding
        text: control.placeholderText
        textFormat: Text.PlainText
        font: control.font
        color: LetheTheme.textMuted
        elide: Text.ElideRight
    }

    Item {
        visible: control.passwordToggle
        anchors.right: parent.right
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        width: 24
        height: 24

        LetheIcon {
            anchors.centerIn: parent
            name: control.passwordVisible ? "eye-off" : "eye"
            size: 14
            color: eyeMa.containsMouse ? LetheTheme.textPrimary : LetheTheme.textSecondary
        }

        MouseArea {
            id: eyeMa
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: control.passwordVisible = !control.passwordVisible
        }
    }

    background: Rectangle {
        radius: LetheTheme.radiusSm
        color: (control.readOnly || !control.enabled) ? LetheTheme.bgElevated : LetheTheme.bgInput
        opacity: control.enabled ? 1.0 : 0.65
        border.width: control.activeFocus ? 1.5 : 1
        border.color: control.invalid
            ? LetheTheme.signalErr
            : (control.activeFocus ? LetheTheme.borderFocus : LetheTheme.borderSubtle)
    }
}
