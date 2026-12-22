import QtQuick
import Theme

Rectangle {
    id: toast
    property string message: ""
    property bool isError: false

    visible: opacity > 0.01
    opacity: message.length > 0 ? 1.0 : 0.0
    implicitWidth: Math.min(460, row.implicitWidth + 28)
    implicitHeight: 38
    radius: LetheTheme.radiusMd
    color: isError ? LetheTheme.signalErrBg : LetheTheme.bgElevated
    border.width: 1
    border.color: isError ? LetheTheme.signalErrBorder : LetheTheme.borderStrong

    Behavior on opacity { NumberAnimation { duration: 140 } }

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 8

        Rectangle {
            width: 7
            height: 7
            radius: 3.5
            anchors.verticalCenter: parent.verticalCenter
            color: toast.isError ? LetheTheme.signalErr : LetheTheme.signalOk
        }

        Text {
            text: toast.message
            font.family: LetheTheme.fontSans
            font.pixelSize: 12
            color: LetheTheme.textPrimary
            elide: Text.ElideRight
            width: Math.min(implicitWidth, 410)
            anchors.verticalCenter: parent.verticalCenter
        }
    }
}
