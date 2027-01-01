pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: view
    required property var book
    required property var trading
    required property var holdingsModel
    required property bool compact
    required property int leg
    signal ordersRequested()
    signal levelChosen(string side, real cents)
    readonly property var bids: book.bids
    readonly property var asks: book.asks
    readonly property bool empty: !bids.length && !asks.length
    readonly property bool tradable: book.hasSnapshot && !book.stale && !!book.tokenId
    readonly property int inset: compact ? 9 : 15
    readonly property int rowHeight: compact ? 21 : 24

    // The authenticated list is scoped to the current token. Match the
    // book's integer price keys and sum outstanding quantities in millionths
    // of a share so partial fills at the same price are counted only once.
    readonly property var ownLevels: {
        const result = { BUY: {}, SELL: {} }
        if ((!trading.allOrders && trading.activeLeg !== leg) || !book.tokenId || !trading.wallet || !trading.ordersReady || trading.ordersError)
            return result
        const orders = trading.orders
        for (const order of orders) {
            if (trading.allOrders && order.asset !== book.tokenId) continue
            const side = String(order.side).toUpperCase()
            const price = Math.round(Number(order.price) * 10000)
            const units = Math.round(Number(order.size) * 1e6) - Math.round(Number(order.matched || 0) * 1e6)
            if ((side !== "BUY" && side !== "SELL") || !(price > 0 && price < 10000) || !(units > 0))
                continue
            const levels = result[side]
            if (!levels[price]) levels[price] = { units: 0, count: 0 }
            levels[price].units += units
            ++levels[price].count
        }
        return result
    }

    // Both halves share the same scale. Distant outliers outside the
    // viewport shouldn't make all visible volume bars look identical.
    readonly property real peak: {
        const first = Math.max(0, Math.floor((ladder.contentY - ladder.originY) / rowHeight))
        const last = Math.min(ladder.count, Math.ceil((ladder.contentY - ladder.originY + ladder.height) / rowHeight))
        let largest = 0
        for (let i = first; i < last; ++i)
            largest = Math.max(largest, bids[i] ? bids[i].size : 0, asks[i] ? asks[i].size : 0)
        return largest
    }
    readonly property string spreadLabel: {
        if (book.spread < 0 || book.bestBid <= 0) return "—"
        const cents = (book.spread * 100).toFixed(book.priceDecimals).replace(".", qsTr(","))
        const percent = (book.spread / book.bestBid * 100).toFixed(2).replace(".", qsTr(","))
        return (width >= 490 ? qsTr("Спред  ") : "") + cents + "¢  (" + percent + "%)"
    }
    spacing: compact ? 6 : 9

    function center() { ladder.positionViewAtBeginning() }
    Connections {
        target: view.book
        function onTokenIdChanged() { Qt.callLater(view.center) }
    }
    Shortcut {
        sequence: "Home"
        enabled: view.visible && ladder.activeFocus
        onActivated: view.center()
    }

    Rectangle {
        id: panel
        Layout.fillWidth: true
        Layout.fillHeight: true
        radius: 8
        color: "#2a272f"
        border.color: "#493c48"

        Item {
            id: interior
            anchors.fill: parent
            anchors.margins: 1
            visible: view.book.hasSnapshot
            opacity: view.book.stale ? 0.48 : 1

            DepthChart {
                id: chart
                objectName: "depthChart"
                width: parent.width
                visible: !view.empty && parent.height >= 94
                // Fit a whole number of rows between the chart and the footer.
                readonly property real targetHeight: parent.height < 142 ? 52 :
                    Math.min(190, Math.max(70, parent.height * 0.31))
                readonly property int rowCount: Math.max(1, Math.round(
                    (parent.height - labels.height - targetHeight) / view.rowHeight))
                height: visible ? parent.height - labels.height - rowCount * view.rowHeight : 0
                bids: view.bids
                asks: view.asks
                lastPrice: view.book.lastPrice
                decimals: view.book.priceDecimals
                compact: view.compact
            }
            Rectangle {
                id: labels
                width: parent.width
                y: chart.height
                height: view.compact ? 26 : 31
                color: "#252129"
                Rectangle { width: parent.width; height: 1; color: "#161317" }
                Rectangle { width: parent.width; height: 1; color: "#161317"; anchors.bottom: parent.bottom }
                component Label: Text {
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#f5eff3"
                    font.pixelSize: view.compact ? 12 : 13
                    font.weight: Font.DemiBold
                }
                Label {
                    x: view.inset
                    text: qsTr("Покупка, ¢")
                }
                Label {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: Math.max(0, parent.width - 2 * (view.inset + rightHeader.width + 7))
                    horizontalAlignment: Text.AlignHCenter
                    color: "#d6cad4"
                    text: view.spreadLabel
                    font.weight: Font.Medium
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 9
                    elide: Text.ElideRight
                }
                Label {
                    id: rightHeader
                    anchors.right: parent.right
                    anchors.rightMargin: view.inset
                    text: qsTr("Продажа, ¢")
                }
            }

            ListView {
                id: ladder
                objectName: "depthList"
                anchors.top: labels.bottom
                anchors.bottom: parent.bottom
                width: parent.width
                model: Math.max(view.bids.length, view.asks.length)
                clip: true
                pixelAligned: true
                boundsBehavior: Flickable.StopAtBounds
                snapMode: ListView.SnapToItem
                ScrollBar.vertical: ScrollBar { width: 7; policy: ScrollBar.AsNeeded }

                delegate: Rectangle {
                    id: pair
                    required property int index
                    width: ladder.width
                    height: view.rowHeight
                    color: index % 2 ? "#222027" : "#2a272f"
                    DepthSide {
                        objectName: "bid" + pair.index
                        width: Math.floor(parent.width / 2)
                        height: parent.height
                        level: view.bids[pair.index] || null
                        ownLevels: view.ownLevels.BUY
                        sell: false
                        best: pair.index === 0
                        maxSize: view.peak
                        decimals: view.book.priceDecimals
                        compact: view.compact
                        book: view.book
                        tradable: view.tradable
                        onChoose: cents => view.levelChosen("BUY", cents)
                    }
                    DepthSide {
                        objectName: "ask" + pair.index
                        x: Math.floor(parent.width / 2) + 1
                        width: parent.width - x
                        height: parent.height
                        level: view.asks[pair.index] || null
                        ownLevels: view.ownLevels.SELL
                        sell: true
                        best: pair.index === 0
                        maxSize: view.peak
                        decimals: view.book.priceDecimals
                        compact: view.compact
                        book: view.book
                        tradable: view.tradable
                        onChoose: cents => view.levelChosen("SELL", cents)
                    }
                }
            }
            Rectangle {
                x: Math.floor(parent.width / 2)
                y: ladder.y
                width: 1
                height: ladder.height
                visible: !view.empty
                color: "#18161b"
            }
            Text {
                x: !view.bids.length ? 0 : parent.width / 2
                y: ladder.y
                width: view.empty ? parent.width : parent.width / 2
                height: ladder.height
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                font.pixelSize: view.compact ? 12 : 14
                color: "#c9bac6"
                visible: !view.bids.length || !view.asks.length
                text: view.empty ? qsTr("Стакан пуст") : !view.bids.length ? qsTr("Нет заявок на покупку") : qsTr("Нет заявок на продажу")
            }
        }

        Column {
            anchors.centerIn: parent
            spacing: 12
            visible: !view.book.hasSnapshot
            BusyIndicator {
                anchors.horizontalCenter: parent.horizontalCenter
                running: parent.visible && view.book.state !== "error"
                visible: running
                palette.dark: "#e2a7be"
            }
            Text {
                width: panel.width - 32
                text: qsTranslate("Backend", view.book.message)
                color: "#cfc1cd"
                font.pixelSize: 14
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }
    }

    GridLayout {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        columns: !holding.visible || width >= orderButtons.implicitWidth + stamp.implicitWidth
                 + Math.max(136, holding.implicitWidth) + 18 ? 2 : 1
        columnSpacing: 6
        rowSpacing: 4
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 12
            Text {
                id: stamp
                Layout.minimumWidth: 0
                color: view.book.stale ? "#f1bd68" : "#ab9ca9"
                font.pixelSize: 12
                text: view.book.hasSnapshot ?
                    (view.book.stale ? qsTr("Данные устарели  ·  ") : qsTr("Обновлено  ")) +
                    Qt.formatTime(view.book.updatedAt, "HH:mm:ss") : ""
                elide: Text.ElideRight
            }
            Text {
                id: holding
                objectName: "holding" + view.leg
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                visible: !!view.trading.wallet && !!view.holdingsModel && !!view.book.tokenId
                readonly property var amount: view.holdingsModel
                    ? view.holdingsModel.positions[view.book.tokenId] : undefined
                readonly property bool failed: !!view.holdingsModel && view.holdingsModel.failed
                text: failed ? qsTr("В портфеле  —")
                    : amount === undefined ? qsTr("В портфеле  …")
                    : qsTr("В портфеле  %1 шт.").arg(Number(amount).toFixed(6)
                        .replace(/\.?0+$/, "").replace(".", qsTr(",")))
                color: failed ? "#f1bd68" : amount > 0 ? "#65e4bf" : "#c4b6c4"
                font.pixelSize: 12
                font.weight: Font.Medium
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                elide: Text.ElideRight
                HoverHandler { id: positionHover }
                ToolTip.visible: positionHover.hovered && (failed || amount !== undefined)
                ToolTip.delay: 400
                ToolTip.text: failed ? qsTr("Не удалось обновить позицию")
                    : amount === undefined ? "" : text + "\n" + qsTr("Позиция обновлена в %1")
                        .arg(Qt.formatTime(view.holdingsModel.updatedAt, "HH:mm:ss"))
            }
        }
        RowLayout {
            id: orderButtons
            Layout.alignment: Qt.AlignRight
            spacing: 6
            ActionButton {
                objectName: "myOrders" + view.leg
                visible: !!view.trading.wallet
                text: qsTr("Мои заявки")
                ink: Object.keys(view.ownLevels.BUY).length || Object.keys(view.ownLevels.SELL).length ? "#f7ca78" : "#cbc0ca"
                onClicked: view.ordersRequested()
            }
            ActionButton {
                objectName: "orderButton"
                text: qsTr("Заявка")
                primary: true
                enabled: view.tradable
                onClicked: view.levelChosen("BUY", view.book.suggestedCents(true))
            }
        }
    }
}
