import QtQuick
import Theme

Rectangle {
    id: panel
    property string title: ""
    property string subtitle: ""

    radius: LetheTheme.radiusMd
    color: LetheTheme.bgSurface
    border.width: 1
    border.color: LetheTheme.borderSubtle
}
