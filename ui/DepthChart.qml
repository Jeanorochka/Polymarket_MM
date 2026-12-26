pragma ComponentBehavior: Bound
import QtQuick

Item {
    id: graph
    required property var bids
    required property var asks
    required property real lastPrice
    required property int decimals
    required property bool compact
    readonly property real bidTotal: bids.length ? bids[bids.length - 1].total : 0
    readonly property real askTotal: asks.length ? asks[asks.length - 1].total : 0
    readonly property real maxTotal: Math.max(bidTotal, askTotal)
    readonly property int inset: compact ? 9 : 15
    readonly property int center: Math.floor(width / 2)
    readonly property real price: lastPrice >= 0 ? lastPrice
        : bids.length && asks.length ? (bids[0].price + asks[0].price) / 2 : -1

    function cents(value) {
        const digits = lastPrice >= 0 || Math.abs(value * Math.pow(10, decimals + 2)
                      - Math.round(value * Math.pow(10, decimals + 2))) < 0.00001
                      ? decimals : decimals + 1
        return (value * 100).toFixed(digits).replace(".", qsTr(",")) + "¢"
    }
    function volume(amount) {
        if (amount > 0 && amount < 0.01) return qsTr("<0,01")
        const scale = amount >= 1e9 ? 1e9 : amount >= 1e6 ? 1e6 : amount >= 1e3 ? 1e3 : 1
        const suffix = scale === 1e9 ? "B" : scale === 1e6 ? "M" : scale === 1e3 ? "K" : ""
        return (amount / scale).toFixed(2).replace(/\.?0+$/, "").replace(".", qsTr(",")) + suffix
    }

    Rectangle {
        x: graph.center
        width: 1
        y: 25
        height: Math.max(0, graph.height - y)
        color: "#161317"
    }
    component Caption: Text {
        height: 25
        font.pixelSize: graph.compact ? 12 : 13
        color: "#d6cad4"
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    Caption {
        x: graph.inset
        width: graph.width * 0.27
        text: graph.volume(graph.bidTotal)
    }
    Caption {
        anchors.horizontalCenter: parent.horizontalCenter
        width: graph.width * 0.4
        horizontalAlignment: Text.AlignHCenter
        color: "#f7eff5"
        font.weight: Font.DemiBold
        text: graph.price < 0 ? "—" : (graph.lastPrice >= 0 ? qsTr("Посл. ") : qsTr("Середина "))
              + graph.cents(graph.price)
    }
    Caption {
        anchors.right: parent.right
        anchors.rightMargin: graph.inset
        width: graph.width * 0.27
        horizontalAlignment: Text.AlignRight
        text: graph.volume(graph.askTotal)
    }

    Canvas {
        id: plot
        anchors.fill: parent
        anchors.topMargin: 26
        antialiasing: true

        // Each side contains all available levels, best first. Each step is
        // one price level. Both sides use the same cumulative quantity scale.
        function drawSide(ctx, levels, sign, stroke, fill) {
            if (!levels.length || !graph.maxTotal) return
            const half = width / 2
            const step = (half - 2) / levels.length
            const baseline = height - 1
            const top = 2
            let x = half + sign
            ctx.beginPath()
            ctx.moveTo(x, baseline)
            for (let i = 0; i < levels.length; ++i) {
                const y = baseline - (baseline - top) * levels[i].total / graph.maxTotal
                ctx.lineTo(x, y)
                x = half + sign * (1 + (i + 1) * step)
                ctx.lineTo(x, y)
            }
            ctx.strokeStyle = stroke
            ctx.lineWidth = graph.compact ? 1.65 : 2
            ctx.lineJoin = "round"
            ctx.stroke()
            ctx.lineTo(x, height)
            ctx.lineTo(half + sign, height)
            ctx.closePath()
            ctx.fillStyle = fill
            ctx.fill()
        }
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            drawSide(ctx, graph.bids, -1, "#31eca4", "#2600c98a")
            drawSide(ctx, graph.asks, 1, "#ff788b", "#22ec506e")
        }
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onVisibleChanged: if (visible) requestPaint()
    }
    onBidsChanged: plot.requestPaint()
    onAsksChanged: plot.requestPaint()

}
