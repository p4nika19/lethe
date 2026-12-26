import QtQuick
import QtQuick.Layouts
import Theme

Item {
    id: root
    property var rxData: []
    property var txData: []
    property real maxRate: 1024
    property string maxRateText: ""
    property bool active: false

    onVisibleChanged: {
        if (visible) canvas.requestPaint()
    }

    Connections {
        target: App
        function onTrafficHistoryChanged() {
            if (root.visible) canvas.requestPaint()
        }
    }

    Connections {
        target: LetheTheme
        function onDarkChanged() {
            if (root.visible) canvas.requestPaint()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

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
                    const ctx = getContext("2d")
                    const w = width
                    const h = height
                    ctx.clearRect(0, 0, w, h)
                    if (w <= 4 || h <= 4) return

                    // Reserve top band for the Y-axis ceiling label so it never collides with the top gridline
                    const padTop = 22
                    const padBottom = 8
                    const plotH = Math.max(8, h - padTop - padBottom)

                    // Subtle horizontal grid lines
                    ctx.strokeStyle = LetheTheme.borderSubtle
                    ctx.lineWidth = 1
                    for (let g = 0; g < 3; ++g) {
                        const gy = Math.round(padTop + plotH * (g / 2.0)) + 0.5
                        ctx.beginPath()
                        ctx.moveTo(0, gy)
                        ctx.lineTo(w, gy)
                        ctx.stroke()
                    }

                    const rx = root.rxData || []
                    const tx = root.txData || []
                    const n = Math.max(rx.length, tx.length)
                    const ceiling = Math.max(1024, root.maxRate)

                    if (n < 2) {
                        return
                    }

                    const capacity = 90
                    const stepX = w / (capacity - 1)
                    const startX = w - (n - 1) * stepX

                    function yFor(val) {
                        const ratio = Math.min(1.0, Math.max(0.0, val / ceiling))
                        return padTop + plotH * (1.0 - ratio)
                    }

                    // RX subtle fill + stroke (guarded on rx.length >= 2)
                    if (rx.length >= 2) {
                        ctx.beginPath()
                        ctx.moveTo(startX, padTop + plotH)
                        for (let i = 0; i < rx.length; ++i) {
                            ctx.lineTo(startX + i * stepX, yFor(rx[i]))
                        }
                        ctx.lineTo(startX + (rx.length - 1) * stepX, padTop + plotH)
                        ctx.closePath()
                        ctx.fillStyle = LetheTheme.rxFill
                        ctx.fill()
                    }

                    // TX line
                    if (tx.length >= 2) {
                        ctx.beginPath()
                        ctx.strokeStyle = LetheTheme.txTrace
                        ctx.lineWidth = 1.4
                        for (let j = 0; j < tx.length; ++j) {
                            const xj = startX + j * stepX
                            const yj = yFor(tx[j])
                            if (j === 0) ctx.moveTo(xj, yj)
                            else ctx.lineTo(xj, yj)
                        }
                        ctx.stroke()
                    }

                    // RX line
                    if (rx.length >= 2) {
                        ctx.beginPath()
                        ctx.strokeStyle = LetheTheme.signalOk
                        ctx.lineWidth = 1.8
                        for (let k = 0; k < rx.length; ++k) {
                            const xk = startX + k * stepX
                            const yk = yFor(rx[k])
                            if (k === 0) ctx.moveTo(xk, yk)
                            else ctx.lineTo(xk, yk)
                        }
                        ctx.stroke()
                    }
                }
            }

            Text {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.leftMargin: 8
                anchors.topMargin: 4
                text: root.maxRateText.length > 0 ? root.maxRateText : App.maxHistoryRateText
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
