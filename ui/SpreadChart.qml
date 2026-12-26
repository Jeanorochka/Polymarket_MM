pragma ComponentBehavior: Bound
import QtQuick

Item {
    id: graph
    required property var points
    required property int step
    // Take one snapshot per response. Boundaries and hover state must all
    // refer to the same series, including while a new period is loading.
    readonly property var series: Array.from(points)
    readonly property int count: series.length
    readonly property real first: series.length ? series[0].x : 0
    readonly property real last: series.length ? series[series.length - 1].x : 0
    readonly property var limits: {
        let low = Infinity, high = -Infinity
        for (const p of series) {
            low = Math.min(low, p.y)
            high = Math.max(high, p.y)
        }
        return series.length ? [low, high] : [0, 0]
    }
    readonly property var selected: {
        if (!pointer.containsMouse || series.length < 2 || pointer.width <= 6) return null
        const time = first + (pointer.mouseX - 3) / (pointer.width - 6) * (last - first)
        let lo = 0, hi = series.length - 1
        while (lo < hi) {
            const mid = Math.floor((lo + hi) / 2)
            if (series[mid].x < time) lo = mid + 1
            else hi = mid
        }
        if (lo > 0 && time - series[lo-1].x < series[lo].x - time) --lo
        return Math.abs(time - series[lo].x) <= step / 2 ? series[lo] : null
    }
    function px(time) { return 3 + (width - 6) * (time - first) / Math.max(1, last - first) }
    function py(value) {
        const range = limits[1] - limits[0]
        return range === 0 ? plot.height / 2 : 5 + (plot.height - 10) * (limits[1] - value) / range
    }
    function format(value) { return value.toFixed(4).replace(".", qsTr(",")) }
    function stamp(t) {
        return Qt.formatDateTime(new Date(t * 1000), last - first >= 86400 ? "dd.MM" : "HH:mm")
    }
    component Caption: Text {
        color: "#bcaeb9"
        font.family: "Hack"
        font.pixelSize: 11
    }
    Caption {
        visible: !graph.selected
        text: qsTr("Мин. %1").arg(graph.format(graph.limits[0]))
    }
    Caption {
        visible: !graph.selected
        anchors.right: parent.right
        text: qsTr("Макс. %1").arg(graph.format(graph.limits[1]))
    }
    Caption {
        anchors.horizontalCenter: parent.horizontalCenter
        color: "#f7dda9"
        text: !graph.selected ? "" : Qt.formatDateTime(new Date(graph.selected.x*1000), "dd.MM HH:mm")
            + "   " + graph.format(graph.selected.y)
    }
    Canvas {
        id: plot
        anchors.fill: parent
        anchors.topMargin: 19
        anchors.bottomMargin: 18
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onVisibleChanged: if (visible) requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            if (graph.count < 2 || height < 10) return
            ctx.strokeStyle = "#392f39"
            ctx.lineWidth = 1
            for (let i=0; i<=2; ++i) {
                const y = Math.floor(5+(height-10)*i/2)+0.5
                ctx.beginPath()
                ctx.moveTo(0, y)
                ctx.lineTo(width, y)
                ctx.stroke()
            }
            if (graph.limits[0] < 0 && graph.limits[1] > 0) {
                ctx.strokeStyle = "#8b7381"
                ctx.beginPath()
                ctx.moveTo(0, graph.py(0))
                ctx.lineTo(width, graph.py(0))
                ctx.stroke()
            }
            ctx.beginPath()
            ctx.lineWidth = 1.55
            ctx.lineJoin = "round"
            ctx.strokeStyle = "#efc182"
            const series = graph.series
            for (let j=0; j<series.length; ++j) {
                const p = series[j], x = graph.px(p.x), y = graph.py(p.y)
                if (j === 0 || p.x - series[j-1].x > graph.step) {
                    ctx.moveTo(x, y)
                    ctx.lineTo(x + 0.9, y)
                } else ctx.lineTo(x, y)
            }
            ctx.stroke()
        }
        MouseArea {
            id: pointer
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.NoButton
            cursorShape: Qt.CrossCursor
        }
        Rectangle {
            visible: !!graph.selected
            x: graph.selected ? graph.px(graph.selected.x) : 0
            width: 1
            height: parent.height
            color: "#886e57"
        }
        Rectangle {
            readonly property var marker: graph.selected || graph.series[graph.series.length - 1]
            x: marker ? graph.px(marker.x) - 3 : 0
            y: marker ? graph.py(marker.y) - 3 : 0
            width: 6
            height: 6
            radius: 3
            color: "#ffda9d"
        }
    }
    onPointsChanged: plot.requestPaint()
    Caption { anchors.bottom: parent.bottom; text: graph.stamp(graph.first) }
    Caption { anchors.bottom: parent.bottom; anchors.right: parent.right; text: graph.stamp(graph.last) }
}
