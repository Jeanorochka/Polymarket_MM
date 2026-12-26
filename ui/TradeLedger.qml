pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "OutcomeStyle.js" as OutcomeStyle

FocusScope {
    id: view
    required property var historyModel
    required property string connectedWallet
    required property bool detached
    required property bool active
    signal toggleWindow()
    readonly property bool compact: width < 760
    readonly property bool small: width < 530
    readonly property bool hasAddress: !!historyModel.address
    readonly property var fills: historyModel.rows
    property bool expanded: false
    property int firstNewRow: -1

    readonly property string fontFamily: ApplicationWindow.window ? ApplicationWindow.window.font.family : "Noto Sans"
    function escapeText(text) {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }
    function money(value, minDigits = 2) {
        if (!isFinite(value)) return "—"
        const parts = value.toFixed(6).split(".")
        const tail = parts[1].replace(/0+$/, "").padEnd(minDigits, "0")
        return parts[0].replace(/\B(?=(\d{3})+(?!\d))/g, " ") + (tail ? qsTr(",") + tail : "")
    }
    function shortAddress(value) {
        return value ? value.slice(0, 8) + "…" + value.slice(-6) : ""
    }
    function stamp(t) {
        return Qt.formatDateTime(t, "dd.MM.yyyy  HH:mm:ss")
    }
    function clearAccount() {
        input.clear()
        historyModel.setAddress("")
        input.forceActiveFocus()
    }
    function lookup() {
        if (!input.acceptableInput) return
        historyModel.setAddress(input.text)
        if (hasAddress) {
            input.clear()
            view.forceActiveFocus()
        }
    }

    Connections {
        target: view.historyModel
        function onAddressChanged() {
            view.expanded = false
            view.firstNewRow = -1
            list.positionViewAtBeginning()
            input.clear()
        }
    }

    // Do not jump the list while older pages or a scrolled position are being read.
    Timer {
        objectName: "historyTimer"
        interval: view.historyModel.error || view.historyModel.feeError ? 60000 : 30000
        repeat: true
        running: view.active && view.hasAddress && !view.historyModel.loading
                 && !view.expanded && (list.atYBeginning || !list.count)
        onTriggered: view.historyModel.refresh()
    }

    component Label: Text {
        color: "#bbaab7"
        font.pixelSize: 13
        textFormat: Text.PlainText
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    component Amount: ColumnLayout {
        id: amt
        required property string title
        required property real value
        property color ink: "#f6ecf3"
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        Layout.minimumWidth: 0
        spacing: 5
        Label {
            text: amt.title
            Layout.fillWidth: true
            font.pixelSize: view.small ? 12 : 14
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 10
        }
        Label {
            text: view.money(amt.value)
            Layout.fillWidth: true
            font.pixelSize: view.compact ? 20 : 26
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 10
            font.family: "Hack"
            font.weight: Font.DemiBold
            color: isFinite(amt.value) ? amt.ink : "#a28e9e"
        }
    }

    component Cell: Label {
        required property var source
        Layout.minimumWidth: 0
        Layout.fillHeight: true
        font.pixelSize: source.header ? 12 : source.wide ? 14 : 12
        color: source.header ? "#c0adbb" : "#f2eaf0"
    }
    component NumberCell: Cell {
        Layout.preferredWidth: source.wide ? 122 : 87
        font.family: source.header ? view.fontFamily : "Hack"
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 10
        horizontalAlignment: Text.AlignRight
    }

    component LedgerRow: Item {
        id: line
        property var row: null
        readonly property bool header: !row
        readonly property bool wide: width > 955
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 15
            anchors.rightMargin: 17
            spacing: line.wide ? 15 : 8
            Cell {
                source: line
                Layout.preferredWidth: line.wide ? 161 : 116
                text: line.header ? qsTr("Дата и время") : line.wide ? view.stamp(line.row.time)
                        : Qt.formatDateTime(line.row.time, "dd.MM.yy HH:mm:ss")
                font.pixelSize: line.header || !line.wide ? 11 : 13
                color: "#bfaebc"
            }
            Cell {
                source: line
                Layout.fillWidth: true
                text: line.header ? qsTr("Рынок") : line.row.title || "—"
                wrapMode: Text.Wrap
                maximumLineCount: 2
                font.weight: line.header ? Font.Normal : Font.Medium
            }
            Cell {
                source: line
                Layout.preferredWidth: line.wide ? 95 : 65
                text: line.header ? qsTr("Исход") : line.row.outcome || "—"
                color: line.header ? "#c0adbb" : OutcomeStyle.ink(line.row.outcome, "#f7eaf1")
            }
            Cell {
                source: line
                Layout.preferredWidth: line.wide ? 90 : 68
                text: line.header ? qsTr("Сторона") : line.row.side === "BUY" ? qsTr("Покупка") : qsTr("Продажа")
                color: line.header ? "#c0adbb" : line.row.side === "BUY" ? "#53dfb7" : "#ff8899"
            }
            NumberCell {
                source: line
                Layout.preferredWidth: line.wide ? 87 : 65
                text: line.header ? qsTr("Цена, ¢") : view.money(line.row.price * 100, 0)
            }
            NumberCell {
                source: line
                text: line.header ? qsTr("Количество") : view.money(line.row.size, 0)
            }
            NumberCell {
                source: line
                text: line.header ? qsTr("Сумма, USDC") : view.money(line.row.amount)
                font.weight: line.header ? Font.Normal : Font.DemiBold
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: view.small ? 9 : 14
        RowLayout {
            Layout.fillWidth: true
            spacing: view.small ? 2 : 9
            Label {
                text: qsTr("Мои сделки")
                font.pixelSize: view.small ? 17 : 21
                font.weight: Font.DemiBold
                color: "#f8eff5"
            }
            Label {
                visible: view.hasAddress && !view.small
                Layout.leftMargin: 8
                text: view.shortAddress(view.historyModel.address)
                font.family: "Hack"
                ToolTip.visible: addressHover.hovered
                ToolTip.text: view.historyModel.address
                HoverHandler { id: addressHover }
            }
            Item { Layout.fillWidth: true }
            ActionButton {
                visible: !view.connectedWallet && view.hasAddress
                text: view.small ? "" : qsTr("Сменить адрес")
                glyph: view.small ? "close" : ""
                hint: qsTr("Сменить адрес")
                onClicked: view.clearAccount()
            }
            ActionButton {
                objectName: "historyReload"
                visible: view.hasAddress
                enabled: !view.historyModel.loading
                glyph: "refresh"
                hint: qsTr("Обновить историю")
                onClicked: {
                    list.positionViewAtBeginning()
                    view.expanded = false
                    view.firstNewRow = -1
                    view.historyModel.refresh()
                }
            }
            ActionButton {
                objectName: "toggleHistoryWindow"
                text: view.small ? "" : view.detached ? qsTr("Вернуть во вкладку") : qsTr("Отделить")
                glyph: view.detached ? "dock" : "detach"
                hint: view.detached ? qsTr("Вернуть во вкладку") : qsTr("Открыть сделки в отдельном окне")
                onClicked: view.toggleWindow()
            }
        }

        Label {
            visible: view.hasAddress && view.small
            Layout.fillWidth: true
            text: view.shortAddress(view.historyModel.address)
            font.family: "Hack"
        }

        Item {
            visible: !view.hasAddress
            Layout.fillWidth: true
            Layout.fillHeight: true
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(505, parent.width - 18)
                spacing: 15
                Label {
                    Layout.fillWidth: true
                    color: "#f4eaf0"
                    font.pixelSize: 19
                    font.weight: Font.DemiBold
                    text: qsTr("История по адресу кошелька")
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Укажите публичный адрес из профиля Polymarket. Для просмотра сделок и комиссий ключ не нужен.")
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    font.pixelSize: 14
                }
                TextField {
                    id: input
                    objectName: "historyAddress"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 44
                    placeholderText: "0x…"
                    placeholderTextColor: "#ab97a7"
                    font.family: "Hack"
                    font.pixelSize: 14
                    selectByMouse: true
                    leftPadding: 12
                    rightPadding: 12
                    clip: true
                    color: "#f4eaf0"
                    validator: RegularExpressionValidator { regularExpression: /\s*0x[0-9a-f]{40}\s*/i }
                    onAccepted: view.lookup()
                    background: Rectangle {
                        radius: 8
                        color: "#211c22"
                        border.color: input.activeFocus ? "#edabc7" : "#493844"
                    }
                }
                Label {
                    visible: !!view.historyModel.error
                    text: qsTranslate("Backend", view.historyModel.error)
                    Layout.fillWidth: true
                    color: "#ff92a2"
                    wrapMode: Text.Wrap
                }
                ActionButton {
                    objectName: "historyShow"
                    text: qsTr("Показать сделки")
                    glyph: "open"
                    primary: true
                    Layout.preferredHeight: 40
                    enabled: input.acceptableInput
                    onClicked: view.lookup()
                }
            }
        }

        Rectangle {
            visible: view.hasAddress
            Layout.fillWidth: true
            implicitHeight: fees.implicitHeight + 28
            color: "#211c23"
            border.color: "#463844"
            radius: 10
            ColumnLayout {
                id: fees
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: view.small ? 11 : 18
                anchors.verticalCenter: parent.verticalCenter
                spacing: 11
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Комиссии за всё время · USDC")
                        font.weight: Font.DemiBold
                        color: "#e5d6e1"
                    }
                    Label {
                        visible: !view.small && Number(view.historyModel.asOf) > 0
                        text: qsTr("Данные на %1").arg(view.stamp(view.historyModel.asOf))
                        font.pixelSize: 12
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: view.small ? 8 : 20
                    Amount { title: qsTr("Списано"); value: view.historyModel.charged }
                    Rectangle { implicitWidth: 1; implicitHeight: 39; color: "#4b3b47" }
                    Amount { title: qsTr("Возвращено"); value: view.historyModel.refunded; ink: "#55dcb5" }
                    Rectangle { implicitWidth: 1; implicitHeight: 39; color: "#4b3b47" }
                    Amount { title: qsTr("Уплачено"); value: view.historyModel.paid; ink: "#ffce88" }
                }
                Label {
                    visible: view.small && Number(view.historyModel.asOf) > 0
                    text: qsTr("Данные на %1").arg(view.stamp(view.historyModel.asOf))
                    font.pixelSize: 11
                }
                Label {
                    visible: !!view.historyModel.feeError || (!view.historyModel.loading && !isFinite(view.historyModel.paid))
                    text: view.historyModel.feeError ? qsTranslate("Backend", view.historyModel.feeError)
                        : qsTr("Polymarket пока не опубликовал итог комиссий.")
                    color: view.historyModel.feeError ? "#ff91a3" : "#c7b6c3"
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }
        }
        Label {
            visible: view.hasAddress && !!view.historyModel.error
            text: qsTranslate("Backend", view.historyModel.error)
            color: "#ff91a3"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
        Rectangle {
            visible: view.hasAddress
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
                LedgerRow {
                    visible: !view.compact
                    Layout.fillWidth: true
                    Layout.preferredHeight: 39
                }
                ListView {
                    id: list
                    objectName: "fillList"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 0
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: view.fills
                    // A QVariantList replacement resets the viewport after countChanged.
                    // Position the list only after that reset has completed.
                    function showNextPage() {
                        if (view.firstNewRow < 0 || count <= view.firstNewRow) return
                        forceLayout()
                        positionViewAtIndex(view.firstNewRow, ListView.Beginning)
                        view.firstNewRow = -1
                    }
                    onCountChanged: if (view.firstNewRow >= 0) Qt.callLater(list.showNextPage)
                    ScrollBar.vertical: ScrollBar { width: 7 }
                    delegate: Rectangle {
                        id: entry
                        required property int index
                        required property var modelData
                        width: list.width
                        height: view.compact ? 87 : 54
                        color: hover.hovered ? "#332832" : index % 2 ? "#201c23" : "#29242c"
                        HoverHandler { id: hover }
                        ToolTip.visible: hover.hovered
                        ToolTip.delay: 600
                        ToolTip.text: view.escapeText(entry.modelData.title) + "\n" + view.escapeText(entry.modelData.wallet)
                                      + "\n" + view.escapeText(entry.modelData.hash)
                        LedgerRow {
                            anchors.fill: parent
                            visible: !view.compact
                            row: entry.modelData
                        }
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 10
                            visible: view.compact
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                color: "#f7eaf1"
                                font.weight: Font.DemiBold
                                text: entry.modelData.title || "—"
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                Label { text: view.stamp(entry.modelData.time); font.pixelSize: 12 }
                                Item { Layout.fillWidth: true }
                                Label {
                                    text: entry.modelData.outcome || "—"
                                    color: OutcomeStyle.ink(entry.modelData.outcome, "#f7eaf1")
                                    Layout.maximumWidth: parent.width * 0.4
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: entry.modelData.side === "BUY" ? qsTr("Покупка") : qsTr("Продажа")
                                    color: entry.modelData.side === "BUY" ? "#53dfb7" : "#ff8899"
                                }
                                Label {
                                    Layout.fillWidth: true
                                    fontSizeMode: Text.HorizontalFit
                                    minimumPixelSize: 10
                                    text: view.money(entry.modelData.size, 0) + " × " + view.money(entry.modelData.price * 100, 0) + "¢"
                                }
                                Label { text: view.money(entry.modelData.amount) + " USDC"; color: "#f7eaf1" }
                            }
                        }
                    }
                }
            }
            Label {
                visible: !view.fills.length
                anchors.centerIn: parent
                text: view.historyModel.loading ? qsTr("Загружаем историю…")
                    : view.historyModel.error ? qsTr("Сделки недоступны") : qsTr("Пока нет сделок")
            }
        }
        RowLayout {
            visible: view.hasAddress
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                font.pixelSize: 12
                text: qsTr("Загружено сделок  %1").arg(view.fills.length)
                    + (view.small || !(Number(view.historyModel.updatedAt) > 0) ? ""
                       : "    ·    " + qsTr("Обновлено  ") + Qt.formatTime(view.historyModel.updatedAt, "HH:mm:ss"))
            }
            ActionButton {
                objectName: "loadMoreFills"
                visible: view.historyModel.more
                enabled: !view.historyModel.loading
                text: qsTr("Ещё сделки")
                onClicked: {
                    view.expanded = true
                    view.firstNewRow = list.count
                    view.historyModel.loadMore()
                }
            }
        }
    }
}
