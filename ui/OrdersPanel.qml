pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "OutcomeStyle.js" as OutcomeStyle

Rectangle {
    id: panel
    objectName: "ordersPanel"
    required property var trading
    required property var session
    required property var book
    readonly property alias dragHandle: handle
    signal dismissed()
    signal detachRequested()
    signal settingsRequested()
    signal editRequested(var order)
    signal cancelRequested(var order)

    readonly property bool connected: !!trading.wallet
    readonly property bool selected: session.marketIndex >= 0 && !!book.tokenId
    readonly property string outcome: session.outcomes[session.outcomeIndex] || ""
    readonly property bool polling: trading.task === "list"
    readonly property bool busy: !!trading.task && !polling
    readonly property bool ready: connected && selected && trading.ordersReady && !trading.ordersError
    readonly property var orders: connected && selected ? trading.instrumentOrders : []
    readonly property bool populated: orders.length > 0
    readonly property bool canAct: ready && !busy && !session.loading && !trading.uncertain
    readonly property string timestamp: Number(trading.ordersUpdatedAt) > 0
        ? Qt.formatTime(trading.ordersUpdatedAt, "HH:mm:ss") : ""
    readonly property color gold: "#f7ca78"
    readonly property int inset: width < 400 ? 12 : 16
    readonly property string warning: {
        if (!connected || !selected) return ""
        if (trading.uncertain) return qsTr("Сверьте результат операции на Polymarket.")
        if (!populated) return ""
        if (!ready) return qsTr("Заявки могли измениться. Обновите список.")
        if (book.stale) return qsTr("Стакан устарел. Заявки можно только снять.")
        return ""
    }

    implicitWidth: 390
    color: "#1e1a20"
    radius: 9
    border.color: "#403640"
    clip: true

    function format(value, digits) {
        return Number(value).toLocaleString(Qt.locale(qsTr("ru_RU")), "f", digits)
            .replace(qsTr(",") === "," ? /(,\d*?[1-9])0+$|,0+$/ : /(\.\d*?[1-9])0+$|\.0+$/, "$1")
    }

    function remaining(order) {
        return Math.max(0, Math.round(Number(order.size) * 1e6)
                        - Math.round(Number(order.matched || 0) * 1e6)) / 1e6
    }

    component OrderAction: AbstractButton {
        id: action
        required property string orderId
        required property color ink
        signal requested()
        property string pressedId: ""
        implicitHeight: 28
        implicitWidth: contentItem.implicitWidth + 18
        hoverEnabled: true
        opacity: enabled ? 1 : 0.42
        // A refresh may reorder the list between mouse-down and release.
        onPressed: pressedId = orderId
        onClicked: if (enabled && pressedId && pressedId === orderId) requested()
        background: Rectangle {
            radius: 6
            color: Qt.rgba(action.ink.r, action.ink.g, action.ink.b,
                           action.down ? 0.22 : action.hovered ? 0.16 : 0.075)
            border.color: action.visualFocus ? action.ink : "transparent"
        }
        contentItem: Text {
            text: action.text
            color: action.ink
            font.pixelSize: 12
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    component Quantity: Column {
        id: field
        required property string label
        required property real value
        property int alignment: Text.AlignLeft
        property color ink: "#f1eaf0"
        spacing: 2
        Text {
            width: parent.width
            horizontalAlignment: field.alignment
            text: field.label
            font.pixelSize: 11
            color: "#b1a1af"
        }
        Text {
            width: parent.width
            horizontalAlignment: field.alignment
            text: panel.format(field.value, 6)
            color: field.ink
            font.family: "Hack"
            font.pixelSize: 14
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 9
            elide: Text.ElideRight
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 1
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: panel.inset
            Layout.rightMargin: panel.inset - 5
            Layout.topMargin: 7
            Layout.bottomMargin: panel.selected ? 1 : 7
            spacing: panel.width < 380 ? 4 : 8
            Item {
                id: handle
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                implicitHeight: 34
                HoverHandler { id: gripHover }
                RowLayout {
                    anchors.fill: parent
                    spacing: 7
                    Grid {
                        columns: 2
                        spacing: 3
                        Repeater {
                            model: 6
                            Rectangle {
                                width: 3
                                height: 3
                                radius: 1.5
                                color: gripHover.hovered ? "#edabc7" : "#93808f"
                            }
                        }
                    }
                    Text {
                        Layout.minimumWidth: 0
                        Layout.maximumWidth: implicitWidth
                        text: qsTr("Мои заявки") + "  ·  " + (panel.trading.activeLeg === 0 ? "A"
                            : panel.trading.activeLeg === 1 ? "B" : "№" + (panel.trading.activeLeg - 1))
                        font.pixelSize: panel.width < 380 ? 16 : 17
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        color: "#f7eff5"
                    }
                    Rectangle {
                        visible: panel.ready || panel.populated
                        implicitHeight: 21
                        implicitWidth: Math.max(23, countLabel.implicitWidth + 12)
                        radius: 6
                        color: panel.populated ? "#423523" : "#372f3b"
                        Text {
                            id: countLabel
                            anchors.centerIn: parent
                            text: String(panel.orders.length)
                            color: panel.populated ? panel.gold : "#c3b7c1"
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                    }
                    Item { Layout.fillWidth: true }
                }
            }
            ActionButton {
                objectName: "popoutOrdersButton"
                glyph: "detach"
                hint: qsTr("Открыть заявки в отдельном окне")
                onClicked: panel.detachRequested()
            }
            ActionButton {
                objectName: "refreshOrders"
                glyph: "refresh"
                hint: qsTr("Обновить заявки")
                visible: panel.connected && panel.selected
                enabled: !panel.trading.task && !panel.session.loading
                onClicked: panel.trading.refresh()
            }
            ActionButton {
                objectName: "closeOrders"
                glyph: "close"
                hint: qsTr("Закрыть")
                onClicked: panel.dismissed()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: panel.inset
            Layout.rightMargin: panel.inset
            Layout.bottomMargin: 11
            visible: panel.selected
            spacing: 7
            Text { text: qsTr("Исход"); color: "#b1a1af"; font.pixelSize: 12 }
            Text {
                objectName: "ordersOutcome"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: panel.outcome
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: OutcomeStyle.ink(panel.outcome, "#f1e8ef")
                font.pixelSize: 13
                font.weight: Font.DemiBold
            }
            Text {
                visible: panel.connected && (panel.ready || panel.populated) && !!panel.timestamp
                text: (panel.ready ? qsTr("Обновлено  ") : qsTr("Данные на  ")) + panel.timestamp
                color: panel.ready ? "#b1a1af" : panel.gold
                font.pixelSize: 12
            }
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: "#403640" }
        Rectangle {
            Layout.fillWidth: true
            visible: !!panel.warning
            color: "#342c21"
            implicitHeight: warningText.implicitHeight + 14
            Text {
                id: warningText
                anchors.centerIn: parent
                width: parent.width - 2 * panel.inset
                text: panel.warning
                font.pixelSize: 12
                color: panel.gold
                wrapMode: Text.Wrap
            }
        }

        ListView {
            id: list
            objectName: "ordersList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            visible: panel.populated
            clip: true
            pixelAligned: true
            model: panel.orders.length
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { width: 7; policy: ScrollBar.AsNeeded }
            delegate: Rectangle {
                id: row
                required property int index
                readonly property var order: panel.orders[index] || ({})
                readonly property bool buy: order.side === "BUY"
                readonly property real unfilled: panel.remaining(order)
                readonly property bool actionable: panel.canAct && !!order.orderId && unfilled > 0
                width: list.width
                height: money.y + money.height + 11
                color: index % 2 ? "#211d23" : "#27222a"
                opacity: panel.ready ? 1 : 0.66
                RowLayout {
                    anchors.top: parent.top
                    anchors.topMargin: 9
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: panel.inset
                    anchors.rightMargin: panel.inset
                    spacing: 6
                    Text {
                        text: row.buy ? qsTr("Покупка") : qsTr("Продажа")
                        color: row.buy ? "#53dfb7" : "#ff8899"
                        font.weight: Font.DemiBold
                        font.pixelSize: 13
                    }
                    Text {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.leftMargin: 3
                        text: panel.format(Number(row.order.price) * 100, 2) + "¢"
                        font.family: "Hack"
                        font.pixelSize: 14
                        font.weight: Font.Bold
                        color: "#ffe2a1"
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: 10
                    }
                    OrderAction {
                        objectName: "editOrder" + row.index
                        orderId: row.order.orderId || ""
                        text: qsTr("Изменить")
                        ink: "#e7c6d6"
                        enabled: row.actionable && row.order.editable !== false
                                 && panel.book.hasSnapshot && !panel.book.stale
                        onRequested: panel.editRequested(row.order)
                    }
                    OrderAction {
                        objectName: "cancelOrder" + row.index
                        orderId: row.order.orderId || ""
                        text: qsTr("Снять")
                        ink: "#ff9daa"
                        enabled: row.actionable
                        onRequested: panel.cancelRequested(row.order)
                    }
                }
                Row {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: panel.inset
                    anchors.rightMargin: panel.inset
                    y: 44
                    spacing: 6
                    readonly property real span: (width - spacing * 2) / 3
                    Quantity {
                        width: parent.span
                        label: qsTr("Объём, шт.")
                        value: Number(row.order.size)
                    }
                    Quantity {
                        width: parent.span
                        label: qsTr("Исполнено")
                        value: Number(row.order.matched || 0)
                        alignment: Text.AlignHCenter
                    }
                    Quantity {
                        width: parent.span
                        label: qsTr("Остаток")
                        value: row.unfilled
                        alignment: Text.AlignRight
                        ink: panel.gold
                    }
                }
                OrderValue {
                    id: money
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: panel.inset
                    anchors.rightMargin: panel.inset
                    y: 84
                    order: row.order
                    rowKey: String(row.index)
                }
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: "#403640" }
            }
        }

        Item {
            visible: !panel.populated
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            clip: true
            Column {
                anchors.centerIn: parent
                width: parent.width - 2 * panel.inset
                spacing: 9
                BusyIndicator {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 30
                    height: 30
                    visible: running
                    running: panel.connected && panel.selected && !panel.ready && panel.polling
                    palette.dark: "#e2a7be"
                }
                Text {
                    objectName: "ordersState"
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: !panel.connected ? qsTr("Кошелёк не подключён")
                        : !panel.selected ? qsTr("Выберите рынок")
                        : panel.ready ? qsTr("Открытых заявок нет")
                        : panel.polling ? qsTr("Получаем заявки…")
                        : panel.trading.ordersError ? qsTr("Список заявок недоступен") : qsTr("Заявки ещё не загружены")
                    color: "#eee4ec"
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    visible: !!text
                    text: panel.connected && panel.selected && !panel.polling && panel.trading.ordersError
                        ? qsTranslate("Backend", panel.trading.ordersError) : ""
                    font.pixelSize: 13
                    color: "#b5a8b4"
                }
                ActionButton {
                    objectName: "ordersSettings"
                    visible: !panel.connected
                    anchors.horizontalCenter: parent.horizontalCenter
                    enabled: !panel.busy
                    glyph: "settings"
                    text: qsTr("Подключить кошелёк")
                    onClicked: panel.settingsRequested()
                }
            }
        }
    }
}
