pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "OutcomeStyle.js" as OutcomeStyle

FocusScope {
    id: view
    required property var trading
    required property var session
    required property var other
    signal toggleWindow()
    signal settingsRequested()
    signal editRequested(var order)
    signal cancelRequested(var order)

    readonly property bool compact: width < 880
    readonly property bool small: width < 620
    readonly property bool wide: width >= 1150
    readonly property bool connected: !!trading.wallet
    readonly property bool reading: trading.task === "list"
    readonly property bool busy: !!trading.task && !reading
    readonly property bool ready: connected && trading.allOrders && trading.ordersReady && !trading.ordersError
    readonly property var orders: connected && trading.allOrders ? trading.orders : []
    readonly property string timestamp: Number(trading.ordersUpdatedAt) > 0
        ? (ready ? qsTr("Обновлено  ") : qsTr("Данные на  ")) + Qt.formatTime(trading.ordersUpdatedAt, "HH:mm:ss") : ""
    readonly property string warning: {
        if (!connected) return ""
        if (trading.uncertain) return qsTr("Сверьте результат операции на Polymarket.")
        if (trading.ordersError) return qsTranslate("Backend", trading.ordersError)
        if (!ready && orders.length) return qsTr("Заявки могли измениться. Обновите список.")
        return ""
    }
    readonly property string fontFamily: ApplicationWindow.window ? ApplicationWindow.window.font.family : "Noto Sans"

    function shortId(text) {
        return text.length > 18 ? text.slice(0, 8) + "…" + text.slice(-6) : text
    }
    function format(value, digits = 6) {
        if (!isFinite(value)) return "—"
        const parts = value.toFixed(digits).split(".")
        const tail = parts[1].replace(/0+$/, "")
        return parts[0].replace(/\B(?=(\d{3})+(?!\d))/g, " ") + (tail ? qsTr(",") + tail : "")
    }
    function escapeText(text) {
        return String(text).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }

    component Label: Text {
        color: "#bbaab7"
        font.pixelSize: 13
        textFormat: Text.PlainText
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    component RowAction: AbstractButton {
        id: action
        required property string identity
        required property color ink
        property string pressedIdentity: ""
        signal requested()
        implicitHeight: 30
        hoverEnabled: true
        opacity: enabled ? 1 : 0.42
        // A poll can reorder rows or report a partial fill while the button is down.
        onPressed: pressedIdentity = identity
        onIdentityChanged: pressedIdentity = ""
        onCanceled: pressedIdentity = ""
        onClicked: if (enabled && pressedIdentity && pressedIdentity === identity) requested()
        background: Rectangle {
            radius: 6
            color: Qt.rgba(action.ink.r, action.ink.g, action.ink.b,
                           action.down ? 0.24 : action.hovered ? 0.17 : 0.08)
            border.color: action.visualFocus ? action.ink : "transparent"
        }
        contentItem: Label {
            text: action.text
            color: action.ink
            font.pixelSize: 12
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
        }
    }

    component Quantity: ColumnLayout {
        id: qty
        required property string title
        required property string value
        property string valueName: ""
        property bool highlight: false
        property bool header: false
        property int alignment: Text.AlignRight
        Layout.fillWidth: view.compact
        Layout.preferredWidth: view.compact ? 1 : view.wide ? 114 : 84
        Layout.minimumWidth: 0
        spacing: 2
        Label {
            Layout.fillWidth: true
            visible: qty.header || view.compact
            font.pixelSize: 12
            horizontalAlignment: qty.alignment
            text: qty.title
        }
        Label {
            Layout.fillWidth: true
            visible: !qty.header
            objectName: qty.valueName
            horizontalAlignment: qty.alignment
            text: qty.value
            color: qty.highlight ? "#f7ca78" : "#f4eaf0"
            font.family: "Hack"
            font.pixelSize: view.wide ? 14 : 13
            font.weight: qty.highlight ? Font.DemiBold : Font.Normal
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 9
        }
    }

    component OrderLine: Item {
        id: line
        property int rowIndex: -1
        property var order: ({})
        readonly property bool header: rowIndex < 0
        readonly property bool legA: !!order.asset && order.asset === view.session.asset
        readonly property bool legB: !!order.asset && order.asset === view.other.asset
        readonly property var selection: legA ? view.session : legB ? view.other : null
        readonly property string title: order.title || (selection && selection.markets[selection.marketIndex])
                || (order.asset ? qsTr("Токен %1").arg(view.shortId(order.asset)) : "—")
        readonly property string outcome: order.outcome || (selection && selection.outcomes[selection.outcomeIndex]) || "—"
        readonly property string details: [order.orderType, order.createdAt > 0
            ? Qt.formatDateTime(new Date(order.createdAt * 1000), view.small ? "dd.MM HH:mm" : "dd.MM.yyyy  HH:mm:ss")
            : ""].filter(Boolean).join("   ·   ")
        readonly property real remaining: Math.max(0, Math.round(Number(order.size) * 1e6)
                                                       - Math.round(Number(order.matched || 0) * 1e6)) / 1e6
        readonly property bool actionable: view.ready && !view.busy && !view.trading.uncertain
            && !!order.orderId && !!order.asset && remaining > 0
        readonly property string identity: JSON.stringify([view.trading.wallet, order.asset, order.orderId,
                                                          order.side, order.price, order.size, order.matched])
        readonly property int inset: view.small ? 10 : 15
        readonly property int gap: view.wide ? 16 : 9

        function actionOrder() {
            if (!selection || (order.title && order.outcome)) return order
            return Object.assign({}, order, {
                title: order.title || selection.markets[selection.marketIndex] || "",
                outcome: order.outcome || selection.outcomes[selection.outcomeIndex] || ""
            })
        }

        RowLayout {
            id: market
            x: line.inset
            y: view.compact ? 7 : 0
            width: (view.compact ? line.width - line.inset : terms.x - line.gap) - x
            height: view.compact ? 35 : line.height
            spacing: 8
            Rectangle {
                visible: line.legA || line.legB
                implicitWidth: line.legA && line.legB ? 39 : 23
                implicitHeight: 23
                radius: 6
                color: line.legA && line.legB ? "#46394a" : line.legA ? "#4c3040" : "#273f55"
                Label {
                    anchors.centerIn: parent
                    text: line.legA && line.legB ? "A/B" : line.legA ? "A" : "B"
                    color: line.legA && line.legB ? "#ebdaed" : line.legA ? "#edabc7" : "#90cdff"
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 3
                Label {
                    objectName: "currentMarket" + line.rowIndex
                    Layout.fillWidth: true
                    text: line.header ? qsTr("Рынок") : line.title
                    color: line.header ? "#bbaab7" : "#f4eaf0"
                    font.pixelSize: line.header ? 12 : view.wide ? 14 : 13
                    font.weight: line.header ? Font.Normal : Font.DemiBold
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                }
                Label {
                    visible: !view.compact && !line.header && !!text
                    Layout.fillWidth: true
                    text: line.details
                    font.pixelSize: 11
                }
            }
            ToolTip.visible: marketHover.hovered && !line.header
            ToolTip.delay: 550
            ToolTip.text: view.escapeText(line.title) + "\n" + view.escapeText(line.outcome)
                          + "\n" + view.escapeText(line.order.asset || "") + "\n" + view.escapeText(line.order.orderId || "")
            HoverHandler { id: marketHover }
        }

        RowLayout {
            id: terms
            width: view.compact ? line.width - line.inset * 2 : view.wide ? 298 : 235
            x: view.compact ? line.inset : numbers.x - line.gap - width
            y: view.compact ? 43 : 0
            height: view.compact ? 23 : line.height
            spacing: line.gap
            Label {
                objectName: "currentOutcome" + line.rowIndex
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: line.header ? qsTr("Исход") : line.outcome
                color: line.header ? "#bbaab7" : OutcomeStyle.ink(line.outcome, "#f7eaf1")
                font.pixelSize: line.header ? 12 : 13
            }
            Label {
                Layout.preferredWidth: view.wide ? 85 : 69
                text: line.header ? qsTr("Сторона") : line.order.side === "BUY" ? qsTr("Покупка") : qsTr("Продажа")
                color: line.header ? "#bbaab7" : line.order.side === "BUY" ? "#53dfb7" : "#ff8899"
                font.pixelSize: line.header ? 12 : 13
                font.weight: line.header ? Font.Normal : Font.DemiBold
            }
            Label {
                Layout.preferredWidth: view.wide ? 83 : 65
                text: line.header ? qsTr("Цена, ¢") : view.format(Number(line.order.price) * 100, 2) + (view.compact ? "¢" : "")
                horizontalAlignment: Text.AlignRight
                color: line.header ? "#bbaab7" : "#f4eaf0"
                font.pixelSize: line.header ? 12 : 14
                font.family: line.header ? view.fontFamily : "Hack"
                font.weight: line.header ? Font.Normal : Font.DemiBold
            }
        }

        RowLayout {
            id: numbers
            width: view.compact ? line.width - line.inset * 2 : implicitWidth
            x: view.compact ? line.inset : actions.x - line.gap - width
            y: view.compact ? 70 : 0
            height: view.compact ? 41 : line.height
            spacing: line.gap
            Quantity {
                header: line.header
                title: qsTr("Объём, шт.")
                value: view.format(Number(line.order.size))
                alignment: view.compact ? Text.AlignLeft : Text.AlignRight
            }
            Quantity {
                header: line.header
                title: qsTr("Исполнено")
                value: view.format(Number(line.order.matched || 0))
                alignment: view.compact ? Text.AlignHCenter : Text.AlignRight
            }
            Quantity {
                valueName: "currentRemaining" + line.rowIndex
                header: line.header
                title: qsTr("Остаток")
                value: view.format(line.remaining)
                highlight: true
            }
        }
        Label {
            visible: view.compact
            x: line.inset
            width: Math.max(0, actions.x - line.gap - x)
            y: actions.y
            height: actions.height
            font.pixelSize: 11
            text: line.details
        }
        Row {
            id: actions
            width: 154
            height: 30
            x: line.width - width - line.inset
            y: view.compact ? 118 : (line.height - height) / 2
            spacing: 6
            Label {
                visible: line.header
                width: 154
                height: 30
                font.pixelSize: 12
                text: qsTr("Действия")
                horizontalAlignment: Text.AlignHCenter
            }
            RowAction {
                objectName: "currentEdit" + line.rowIndex
                width: 86
                visible: !line.header
                identity: line.identity
                text: qsTr("Изменить")
                ink: "#e7c6d6"
                enabled: line.actionable && !!line.order.editable
                onRequested: view.editRequested(line.actionOrder())
                ToolTip.visible: editHover.hovered && !line.order.editable
                ToolTip.delay: 450
                ToolTip.text: qsTr("Изменить можно только активную заявку GTC.")
                HoverHandler { id: editHover; enabled: true }
            }
            RowAction {
                objectName: "currentCancel" + line.rowIndex
                width: 62
                visible: !line.header
                identity: line.identity
                text: qsTr("Снять")
                ink: "#ff9daa"
                enabled: line.actionable
                onRequested: view.cancelRequested(line.actionOrder())
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: view.small ? 8 : 13
        RowLayout {
            Layout.fillWidth: true
            spacing: view.small ? 4 : 9
            Label {
                Layout.minimumWidth: 0
                text: qsTr("Текущие заявки")
                font.pixelSize: view.small ? 17 : 21
                font.weight: Font.DemiBold
                color: "#f8eff5"
            }
            Rectangle {
                visible: view.ready || !!view.orders.length
                implicitWidth: Math.max(25, count.implicitWidth + 12)
                implicitHeight: 23
                radius: 6
                color: view.orders.length ? "#423523" : "#372f3b"
                Label {
                    id: count
                    objectName: "currentCount"
                    anchors.centerIn: parent
                    text: String(view.orders.length)
                    color: view.orders.length ? "#f7ca78" : "#c3b7c1"
                    font.weight: Font.DemiBold
                }
            }
            Label {
                visible: view.connected && !view.small
                Layout.leftMargin: 8
                text: view.shortId(view.trading.wallet)
                font.family: "Hack"
                ToolTip.visible: addressHover.hovered
                ToolTip.text: view.trading.wallet
                HoverHandler { id: addressHover }
            }
            Item { Layout.fillWidth: true }
            Label {
                visible: view.connected && !view.small
                font.pixelSize: 12
                text: view.timestamp
                color: view.ready ? "#bbaab7" : "#f7ca78"
            }
            ActionButton {
                objectName: "currentRefresh"
                visible: view.connected
                enabled: !view.trading.task
                glyph: "refresh"
                hint: qsTr("Обновить заявки")
                onClicked: view.trading.refresh()
            }
            ActionButton {
                objectName: "toggleOrdersWindow"
                text: view.small ? "" : qsTr("К стакану")
                glyph: "dock"
                hint: qsTr("Вернуться к стакану")
                onClicked: view.toggleWindow()
            }
        }
        RowLayout {
            visible: view.connected && view.small
            Layout.fillWidth: true
            Label {
                text: view.shortId(view.trading.wallet)
                font.family: "Hack"
                font.pixelSize: 12
            }
            Item { Layout.fillWidth: true }
            Label {
                font.pixelSize: 12
                text: view.timestamp
                color: view.ready ? "#bbaab7" : "#f7ca78"
            }
        }
        Label {
            visible: !!view.warning
            Layout.fillWidth: true
            text: view.warning
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            color: view.trading.ordersError ? "#ff91a3" : "#f7ca78"
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            color: "#1d191f"
            border.color: "#403640"
            radius: 9
            clip: true
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 1
                spacing: 0
                OrderLine {
                    visible: !view.compact && view.connected
                    Layout.fillWidth: true
                    Layout.preferredHeight: 39
                }
                ListView {
                    id: list
                    objectName: "currentList"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 0
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: view.orders.length
                    ScrollBar.vertical: ScrollBar { width: 7 }
                    delegate: Rectangle {
                        id: entry
                        required property int index
                        width: list.width
                        height: view.compact ? 158 : 69
                        color: hover.hovered ? "#332832" : index % 2 ? "#201c23" : "#29242c"
                        opacity: view.ready ? 1 : 0.66
                        HoverHandler { id: hover }
                        OrderLine {
                            anchors.fill: parent
                            rowIndex: entry.index
                            order: view.orders[entry.index] || ({})
                        }
                    }
                }
            }
            ColumnLayout {
                visible: !view.orders.length
                anchors.centerIn: parent
                width: parent.width - 30
                spacing: 14
                Label {
                    objectName: "currentState"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: !view.connected ? qsTr("Кошелёк не подключён")
                        : view.ready ? qsTr("Открытых заявок нет")
                        : view.reading ? qsTr("Получаем заявки…")
                        : view.trading.ordersError ? qsTr("Список заявок недоступен") : qsTr("Заявки ещё не загружены")
                    color: "#f4eaf0"
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                }
                ActionButton {
                    objectName: "currentLogin"
                    visible: !view.connected
                    Layout.alignment: Qt.AlignHCenter
                    enabled: !view.busy
                    primary: true
                    text: qsTr("Подключить кошелёк")
                    onClicked: view.settingsRequested()
                }
            }
        }
    }
}
