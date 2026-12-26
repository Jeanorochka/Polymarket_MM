pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

Rectangle {
    id: panel
    required property var stats
    readonly property bool dense: height < 630
    readonly property string prompt: stats.duplicate ? qsTr("Выбран один и тот же исход")
        : !stats.paired ? qsTr("Выберите оба исхода")
        : !isFinite(stats.spread) ? qsTr("Ждём обе стороны стаканов") : ""
    color: "#1e1a20"
    radius: 10
    border.color: "#403640"

    function number(value, decimals) {
        if (!isFinite(value)) return "—"
        return (value > 0 ? "+" : "") + value.toFixed(decimals).replace(".", qsTr(","))
    }
    function cents(value) {
        return isFinite(value) ? (value*100).toFixed(3).replace(/\.?0+$/, "").replace(".", qsTr(",")) + "¢" : "—"
    }
    function detail(live) {
        const n = live ? stats.liveCount : stats.historyCount
        if (!live && stats.loading && !n) return qsTr("Загружаем историю…")
        if (!live && stats.error) return qsTr("История недоступна")
        if (!stats.paired || (live && !isFinite(stats.spread))) return ""
        if (!live && !n) return qsTr("Нет общих точек")
        if (n < stats.minimumCount) return (live ? qsTr("Сбор данных") : qsTr("Мало данных")) + "  " + n + " / " + stats.minimumCount
        if (!isFinite(live ? stats.live : stats.historical)) return qsTr("Нет вариации")
        return "n = " + n
    }

    component Label: Text {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        color: "#c5b8c2"
        font.pixelSize: 12
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 10
        elide: Text.ElideRight
    }
    component Rule: Rectangle {
        Layout.fillWidth: true
        implicitHeight: 1
        color: "#3d323c"
    }
    component Metric: ColumnLayout {
        id: metric
        required property bool live
        readonly property real value: live ? panel.stats.live : panel.stats.historical
        Layout.fillWidth: true
        spacing: panel.dense ? 4 : 7
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Label {
                text: metric.live ? qsTr("Текущая корреляция") : qsTr("Историческая корреляция")
                font.pixelSize: 14
                font.weight: Font.DemiBold
                color: "#f4eaf1"
            }
            ActionButton {
                objectName: "historyRefresh"
                visible: !metric.live
                enabled: panel.stats.paired && !panel.stats.loading
                Layout.preferredHeight: 24
                Layout.preferredWidth: 24
                glyph: "refresh"
                hint: qsTr("Обновить историю")
                onClicked: panel.stats.refresh()
            }
        }
        Segments {
            Layout.fillWidth: true
            objectName: metric.live ? "liveWindow" : "historyWindow"
            labels: metric.live ? [qsTr("5 мин"), qsTr("15 мин"), qsTr("1 ч")]
                                : [qsTr("1 д"), qsTr("7 д"), qsTr("30 д")]
            current: metric.live ? [5,15,60].indexOf(panel.stats.minutes) : [1,7,30].indexOf(panel.stats.days)
            onPicked: index => {
                if (metric.live) panel.stats.minutes = [5,15,60][index]
                else panel.stats.days = [1,7,30][index]
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Text {
                objectName: metric.live ? "liveValue" : "historyValue"
                text: panel.number(metric.value, 3)
                color: !isFinite(metric.value) ? "#ada0ac" : metric.value > 0 ? "#57deba" : metric.value < 0 ? "#ff8e9b" : "#f1e7eb"
                font.family: "Hack"
                font.pixelSize: panel.dense ? 21 : 25
                font.weight: Font.DemiBold
            }
            Label {
                text: metric.live ? qsTr("Шаг 1 с") : qsTr("Шаг %1 мин").arg(panel.stats.stepMinutes)
                horizontalAlignment: Text.AlignRight
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 4
            radius: 2
            color: "#443843"
            Rectangle {
                height: 4
                x: metric.value < 0 ? parent.width / 2 - width : parent.width / 2
                width: isFinite(metric.value) ? Math.abs(metric.value) * parent.width / 2 : 0
                color: metric.value < 0 ? "#ee8294" : "#46d5a9"
                radius: 2
            }
            Rectangle {
                anchors.centerIn: parent
                height: 8
                width: 1
                color: "#ae9eac"
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Label { text: "−1"; Layout.fillWidth: false }
            Label {
                text: panel.detail(metric.live)
                color: !metric.live && panel.stats.error ? "#ff9ba7" : "#c5b8c2"
                horizontalAlignment: Text.AlignHCenter
            }
            Label { text: "+1"; Layout.fillWidth: false }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: panel.dense ? 11 : 15
        spacing: panel.dense ? 6 : 11
        RowLayout {
            Layout.fillWidth: true
            Label {
                text: qsTr("Лог-спред")
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: "#f4eaf1"
            }
            Text {
                text: "ln(A / B)"
                color: "#cbbdca"
                font.family: "Hack"
                font.pixelSize: 13
            }
        }
        Label {
            objectName: "logSpread"
            text: panel.number(panel.stats.spread, 5)
            color: isFinite(panel.stats.spread) ? "#ffce88" : "#ada0ac"
            font.family: "Hack"
            font.pixelSize: panel.dense ? 26 : 31
            font.weight: Font.DemiBold
        }
        RowLayout {
            Layout.fillWidth: true
            Label { text: "A  " + panel.cents(panel.stats.midA); color: "#edabc7"; font.pixelSize: 14 }
            Label { text: qsTr("Середина"); Layout.fillWidth: false }
            Label { text: "B  " + panel.cents(panel.stats.midB); color: "#90cdff"; horizontalAlignment: Text.AlignRight; font.pixelSize: 14 }
        }
        Label {
            visible: !!panel.prompt
            text: panel.prompt
            color: panel.stats.duplicate ? "#f1bd68" : "#cbbecc"
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            Column {
                anchors.centerIn: parent
                width: parent.width
                visible: !panel.stats.paired && !panel.stats.duplicate && parent.height > 100
                spacing: 9
                Text {
                    width: parent.width
                    color: "#bfaebc"
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Обе ссылки можно вставить сразу, по одной на строку")
                }
                Text {
                    width: parent.width
                    color: "#a895a4"
                    font.family: "Hack"
                    font.pixelSize: 12
                    horizontalAlignment: Text.AlignHCenter
                    text: "A  Ctrl+1     B  Ctrl+2"
                }
            }
            SpreadChart {
                id: spreadChart
                objectName: "spreadChart"
                anchors.fill: parent
                points: panel.stats.series
                step: panel.stats.stepMinutes * 60
                visible: count > 1 && height > 60
            }
            Text {
                anchors.centerIn: parent
                width: parent.width
                color: panel.stats.error ? "#ff9ba7" : "#ae9eac"
                font.pixelSize: 12
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                visible: !spreadChart.visible && parent.height > 55 && panel.stats.paired
                text: panel.stats.error ? qsTranslate("Backend", panel.stats.error)
                    : panel.stats.loading ? qsTr("Загружаем историю…") : qsTr("Недостаточно данных для графика")
            }
        }
        Rule {}
        Label {
            text: qsTr("Корреляция Пирсона")
            color: "#ddced9"
            font.pixelSize: 13
            visible: !panel.dense
        }
        Segments {
            objectName: "basis"
            Layout.fillWidth: true
            labels: [qsTr("Цены"), qsTr("Лог-доходности")]
            current: panel.stats.returns ? 1 : 0
            onPicked: index => panel.stats.returns = index === 1
        }
        Metric { live: true }
        Rule {}
        Metric { live: false }
    }
}
