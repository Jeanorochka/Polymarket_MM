pragma ComponentBehavior: Bound
import QtQuick

Item {
    id: values
    required property var order
    required property string rowKey
    readonly property real filled: Number(order.matched || 0)
    readonly property real quantity: Number(order.size)
    readonly property bool stacked: open.visible && full.width + open.width + 14 > width
    implicitHeight: stacked ? full.height + 3 + open.height : full.height

    // CLOB prices are already in pUSD per share. Use the limit price for
    // both amounts, independent of the actual execution prices and fees.
    function amount(shares) {
        const value = Number(order.price) * shares
        if (!isFinite(value) || value < 0) return "—"
        if (value > 0 && value < 0.000001) return "<0" + qsTr(",") + "000001 pUSD"
        const formatted = value.toLocaleString(Qt.locale(qsTr("ru_RU")), "f", 6)
        return formatted.replace(/([.,]\d{2,}?)0+$/, "$1") + " pUSD"
    }
    component Metric: Row {
        id: metric
        required property string label
        required property string key
        required property string value
        spacing: 6
        Text {
            anchors.baseline: number.baseline
            text: metric.label
            color: "#b9aaba"
            font.pixelSize: 12
        }
        Text {
            id: number
            objectName: metric.key + values.rowKey
            text: metric.value
            textFormat: Text.PlainText
            color: "#f4eaf0"
            font.family: "Hack"
            font.weight: Font.DemiBold
            font.pixelSize: 13
        }
    }
    Metric {
        id: full
        label: qsTr("Сумма заявки")
        key: "orderValue"
        value: values.amount(values.quantity)
    }
    Metric {
        id: open
        visible: values.filled > 0 && values.filled < values.quantity
        x: values.stacked ? 0 : values.width - width
        y: values.stacked ? full.height + 3 : 0
        label: qsTr("Открыто")
        key: "openValue"
        value: values.amount(Math.max(0, Math.round(values.quantity * 1e6)
                                    - Math.round(values.filled * 1e6)) / 1e6)
    }
}
