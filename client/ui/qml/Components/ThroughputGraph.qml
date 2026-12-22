import QtQuick
import QtQuick.Layouts
import Theme

Item {
    id: root
    property var rxData: []
    property var txData: []
    property real maxRate: 1024
    property bool active: false

    onRxDataChanged: canvas.requestPaint()
    onTxDataChanged: canvas.requestPaint()
    onMaxRateChanged: canvas.requestPaint()

    Connections {
        target: LetheTheme
        function onDarkChanged() { canvas.requestPaint() }
    }

    function formatScale(bps) {
        if (bps >= 1024 * 1024) return (bps / (1024 * 1024)).toFixed(1) + " MiB/s"
        if (bps >= 1024) return (bps / 1024).toFixed(0) + " KiB/s"
        return Math.round(bps) + " B/s"
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 6

        RowLayout {
            Layout.fillWidth: true

            Text {
                text: qsTr("LIVE THROUGHPUT")
                font.family: LetheTheme.fontMono
                font.pixelSize: 10
                font.weight: Font.DemiBold
                font.letterSpacing: 1.0
                color: LetheTheme.textMuted
            }

            Item { Layout.fillWidth: true }

            Row {
                spacing: 14

                Row {
                    spacing: 5
                    Rectangle { width: 10; height: 2; anchors.verticalCenter: parent.verticalCenter; color: LetheTheme.signalOk }
                    Text {
                        text: qsTr("RX · peak %1").arg(App.peakRxText)
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 11
                        color: LetheTheme.textSecondary
                    }
                }

                Row {
                    spacing: 5
                    Rectangle { width: 10; height: 2; anchors.verticalCenter: parent.verticalCenter; color: LetheTheme.txTrace }
                    Text {
                        text: qsTr("TX · peak %1").arg(App.peakTxText)
                        font.family: LetheTheme.fontMono
                        font.pixelSize: 11
                        color: LetheTheme.textSecondary
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: LetheTheme.radiusSm
            color: LetheTheme.bgInput
            border.width: 1
            border.color: LetheTheme.borderSubtle
            clip: true

            Canvas {
                id: canvas
                anchors.fill: parent
                anchors.margins: 1

                onPaint: {
                    var ctx = getContext("2d")
                    var w = width
                    var h = height
                    ctx.clearRect(0, 0, w, h)
                    if (w <= 4 || h <= 4) return

                    var padTop = 14
                    var padBottom = 8
                    var plotH = h - padTop - padBottom

                    // Subtle horizontal grid lines
                    ctx.strokeStyle = LetheTheme.borderSubtle
                    ctx.lineWidth = 1
                    for (var g = 0; g < 3; ++g) {
                        var gy = Math.round(padTop + plotH * (g / 2.0)) + 0.5
                        ctx.beginPath()
                        ctx.moveTo(0, gy)
                        ctx.lineTo(w, gy)
                        ctx.stroke()
                    }

                    var rx = root.rxData || []
                    var tx = root.txData || []
                    var n = Math.max(rx.length, tx.length)
                    var ceiling = Math.max(1024, root.maxRate)

                    if (n < 2) {
                        return
                    }

                    var capacity = 90
                    var stepX = w / (capacity - 1)
                    var startX = w - (n - 1) * stepX

                    function yFor(val) {
                        var ratio = Math.min(1.0, Math.max(0.0, val / ceiling))
                        return padTop + plotH * (1.0 - ratio)
                    }

                    // RX subtle fill
                    ctx.beginPath()
                    ctx.moveTo(startX, padTop + plotH)
                    for (var i = 0; i < rx.length; ++i) {
                        ctx.lineTo(startX + i * stepX, yFor(rx[i]))
                    }
                    ctx.lineTo(startX + (rx.length - 1) * stepX, padTop + plotH)
                    ctx.closePath()
                    ctx.fillStyle = LetheTheme.rxFill
                    ctx.fill()

                    // TX line
                    if (tx.length >= 2) {
                        ctx.beginPath()
                        ctx.strokeStyle = LetheTheme.txTrace
                        ctx.lineWidth = 1.4
                        for (var j = 0; j < tx.length; ++j) {
                            var xj = startX + j * stepX
                            var yj = yFor(tx[j])
                            if (j === 0) ctx.moveTo(xj, yj)
                            else ctx.lineTo(xj, yj)
                        }
                        ctx.stroke()
                    }

                    // RX line
                    ctx.beginPath()
                    ctx.strokeStyle = LetheTheme.signalOk
                    ctx.lineWidth = 1.8
                    for (var k = 0; k < rx.length; ++k) {
                        var xk = startX + k * stepX
                        var yk = yFor(rx[k])
                        if (k === 0) ctx.moveTo(xk, yk)
                        else ctx.lineTo(xk, yk)
                    }
                    ctx.stroke()
                }
            }

            Text {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.margins: 6
                text: root.formatScale(root.maxRate)
                font.family: LetheTheme.fontMono
                font.pixelSize: 10
                color: LetheTheme.textMuted
            }

            Text {
                visible: !root.active && (!root.rxData || root.rxData.length < 2)
                anchors.centerIn: parent
                text: qsTr("IDLE · CONNECT A TUNNEL TO MONITOR LIVE TELEMETRY")
                font.family: LetheTheme.fontMono
                font.pixelSize: 11
                font.letterSpacing: 0.8
                color: LetheTheme.textMuted
            }
        }
    }
}
