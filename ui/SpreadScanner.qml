pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "OutcomeStyle.js" as OutcomeStyle

FocusScope {
    id: view
    required property var scanner
    property bool allowWindows: false
    property bool canOpenWindow: false
    signal openMarket(int leg, string url, string asset)
    signal openWindow(string url, string asset)

    readonly property bool compact: width < 870
    readonly property bool small: width < 570
    readonly property bool wide: width >= 1150
    readonly property string limitText: scanner ? format(scanner.maxSpreadPercent) + "%" : "—"
    readonly property bool running: !!scanner && scanner.running
    readonly property bool countingTrades: running && scanner.countingTrades
    readonly property bool feedFailed: !!scanner && scanner.tradeFeedFailed
    readonly property bool filtered: !!scanner && scanner.minTrades > 0
    readonly property bool validDraft: spreadInput.valid && tradesInput.valid
    readonly property bool changed: !!scanner && (!validDraft || spreadInput.value !== scanner.maxSpreadPercent
                                                   || tradesInput.value !== scanner.minTrades)
    readonly property string tradeFilter: filtered
        ? qsTr("Мин. сделок за %1 мин").arg(scanner.windowMinutes) + " · " + scanner.minTrades
        : qsTr("Без фильтра сделок")
    readonly property string tradePeriod: filtered && Number(scanner.scanStartedAt) > 0
        ? qsTr("Оба исхода за %1 мин до %2").arg(scanner.windowMinutes)
            .arg(Qt.formatTime(scanner.scanStartedAt, "HH:mm:ss")) : tradeFilter
    readonly property var rows: scanner ? scanner.rows : []
    readonly property bool dated: !!scanner && Number(scanner.updatedAt) > 0
    readonly property string error: scanner && scanner.error ? qsTranslate("Backend", scanner.error) : ""
    readonly property bool incomplete: !!scanner && !running && (!!error || scanner.skipped > 0 || scanner.skippedTrades > 0
        || scanner.scanned < scanner.discovered || (rows.length > 0 && !dated))
    readonly property string timestamp: dated && !running
        ? qsTr("Обновлено  ") + Qt.formatTime(scanner.updatedAt, "HH:mm:ss") : ""
    readonly property string status: countingTrades ? qsTr("Загружаем сделки")
        : running ? qsTr("Предварительные результаты")
        : feedFailed ? qsTr("Ошибка ленты") : incomplete ? qsTr("Неполные результаты") : dated ? qsTr("Готово") : ""
    readonly property color statusInk: incomplete ? "#f7ca78" : running ? "#edabc7" : "#53dfb7"
    readonly property int inset: small ? 10 : 15
    readonly property int gap: small ? 5 : wide ? 16 : 10

    function showAppliedFilters() {
        if (!scanner) return
        spreadInput.text = String(scanner.maxSpreadPercent).replace(".", qsTr(","))
        tradesInput.text = String(scanner.minTrades)
    }
    function applyFilters(skipTrades = false) {
        if (!scanner || !spreadInput.valid || (!skipTrades && !tradesInput.valid)) return
        if (scanner.startWithFilters(spreadInput.value, skipTrades ? 0 : tradesInput.value)) {
            showAppliedFilters()
            forceActiveFocus()
        }
    }
    Component.onCompleted: showAppliedFilters()

    function format(value, digits = 2) {
        if (value === undefined || value === null || !isFinite(value)) return "—"
        const parts = Number(value).toFixed(digits).split(".")
        const tail = parts[1].replace(/0+$/, "")
        return parts[0].replace(/\B(?=(\d{3})+(?!\d))/g, " ") + (tail ? qsTr(",") + tail : "")
    }

    component Label: Text {
        color: "#bbaab7"
        font.pixelSize: 12
        textFormat: Text.PlainText
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    component FilterField: TextField {
        id: field
        required property bool percent
        readonly property real value: Number(text.replace(",", "."))
        readonly property bool valid: acceptableInput && text.length > 0 && value <= 1000000
                                      && value >= (percent ? 0.01 : 0)
        y: filterBar.fieldTop
        height: 32
        padding: 7
        clip: true
        selectByMouse: true
        inputMethodHints: percent ? Qt.ImhFormattedNumbersOnly : Qt.ImhDigitsOnly
        horizontalAlignment: Text.AlignHCenter
        font.family: "Hack"
        font.pixelSize: 14
        color: "#f8eff5"
        selectionColor: "#884e66"
        validator: RegularExpressionValidator {
            regularExpression: field.percent ? /[0-9]{1,7}([.,][0-9]{1,2})?/ : /[0-9]{1,7}/
        }
        background: Rectangle {
            radius: 7
            color: "#211c22"
            border.color: !field.valid ? "#ff91a3" : field.activeFocus ? "#edabc7" : "#514451"
        }
        onAccepted: if (view.validDraft && (!view.running || view.changed)) view.applyFilters()
        Keys.onEscapePressed: {
            view.showAppliedFilters()
            view.forceActiveFocus()
        }
    }
    component Status: Row {
        visible: !!view.status
        spacing: 7
        Rectangle {
            width: 7
            height: 7
            radius: 4
            color: view.statusInk
            anchors.verticalCenter: parent.verticalCenter
        }
        Label { text: view.status; color: view.statusInk }
    }
    // Rankings change as batches arrive. A press must still refer to the
    // same market and outcome when the mouse is released.
    component MarketAction: AbstractButton {
        id: button
        required property string identity
        property string pressedIdentity: ""
        signal requested()
        hoverEnabled: true
        onPressed: pressedIdentity = identity
        onIdentityChanged: pressedIdentity = ""
        onCanceled: pressedIdentity = ""
        onClicked: if (enabled && pressedIdentity && pressedIdentity === identity) requested()
        ToolTip.visible: hovered && !!ToolTip.text
        ToolTip.delay: 450
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        background: Rectangle {
            radius: 6
            color: button.down ? "#4b3b4a" : button.hovered ? "#3d323d" : "transparent"
            border.color: button.visualFocus ? "#e7c6d6" : "transparent"
        }
    }

    component Quote: ColumnLayout {
        id: quote
        required property bool header
        required property string title
        required property color ink
        required property real cents
        property real size: 0
        property bool spread: false
        property real percent: 0
        property string valueName: ""
        property string centsName: ""
        Layout.alignment: view.compact ? Qt.AlignTop : Qt.AlignVCenter
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        Layout.minimumWidth: 0
        spacing: 2
        Label {
            visible: quote.header || view.compact
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignRight
            font.pixelSize: view.small ? 11 : 12
            text: quote.title
            color: quote.spread ? "#f7ca78" : "#bbaab7"
        }
        Label {
            visible: !quote.header
            objectName: quote.valueName
            Layout.fillWidth: true
            text: quote.spread ? view.format(quote.percent) + "%" : view.format(quote.cents, 4) + "¢"
            horizontalAlignment: Text.AlignRight
            color: quote.ink
            font.family: "Hack"
            font.weight: Font.DemiBold
            font.pixelSize: view.wide ? 15 : 14
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 10
        }
        Label {
            visible: !quote.header && !quote.spread
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignRight
            text: qsTr("%1 шт.").arg(view.format(quote.size, 6))
            font.pixelSize: view.small ? 11 : 12
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 9
            ToolTip.visible: sizeHover.hovered && truncated
            ToolTip.delay: 450
            ToolTip.text: text
            HoverHandler { id: sizeHover }
        }
        RowLayout {
            visible: !quote.header && quote.spread
            Layout.fillWidth: true
            spacing: 6
            Rectangle {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                implicitHeight: 4
                radius: 2
                color: "#463940"
                Rectangle {
                    width: view.scanner ? parent.width * Math.min(1, quote.percent / view.scanner.maxSpreadPercent) : 0
                    height: parent.height
                    radius: 2
                    color: "#e5b563"
                }
            }
            Label {
                objectName: quote.centsName
                text: view.format(quote.cents, 4) + "¢"
                font.pixelSize: view.small ? 11 : 12
            }
        }
    }

    component ResultRow: Item {
        id: line
        property int rowIndex: -1
        property var entry: ({})
        readonly property bool header: rowIndex < 0
        readonly property string url: entry.link || ""
        readonly property string identity: url + "|" + (entry.asset || "")
        readonly property bool valid: /^https:\/\/(?:www\.)?polymarket\.com\/(?:event|market)\/\S+$/.test(url)
        readonly property int marketX: view.inset + (view.small ? 27 : 36)
        readonly property int marketEnd: view.compact ? actions.x - view.gap : metrics.x - view.gap
        Label {
            x: view.inset
            y: view.compact ? 8 : 0
            width: line.marketX - x - view.gap
            height: view.compact ? 32 : parent.height
            text: line.header ? "№" : String(line.rowIndex + 1)
            font.weight: line.header ? Font.Normal : Font.DemiBold
            font.pixelSize: line.header ? 12 : 14
            color: !line.header && line.rowIndex < 3 ? "#f7ca78" : "#bbaab7"
        }
        Label {
            id: question
            objectName: "scannerQuestion" + line.rowIndex
            x: line.marketX
            width: Math.max(0, line.marketEnd - x)
            y: view.compact ? 5 : line.header ? 0 : (line.height - 46) / 2
            height: view.compact ? 36 : line.header ? line.height : 21
            text: line.header ? qsTr("Рынок") : line.entry.question || "—"
            font.pixelSize: line.header ? 12 : view.wide ? 14 : 13
            color: line.header ? "#bbaab7" : "#f4eaf0"
            font.weight: line.header ? Font.Normal : Font.DemiBold
            wrapMode: view.compact ? Text.Wrap : Text.NoWrap
            maximumLineCount: view.compact ? 2 : 1
            ToolTip.visible: questionHover.hovered && truncated
            ToolTip.delay: 450
            ToolTip.text: text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
            HoverHandler { id: questionHover }
        }
        MarketAction {
            id: external
            objectName: "scannerLink" + line.rowIndex
            visible: !line.header
            enabled: line.valid
            x: line.marketX
            width: Math.max(0, copy.x - x - 5)
            y: question.y + question.height
            height: 26
            identity: line.identity
            text: line.url
            ToolTip.text: line.url
            onRequested: Qt.openUrlExternally(line.url)
            contentItem: RowLayout {
                spacing: 5
                Glyph {
                    name: "detach"
                    ink: linkLabel.color
                    implicitWidth: 13
                    implicitHeight: 13
                }
                Label {
                    id: linkLabel
                    Layout.fillWidth: true
                    text: line.url
                    color: external.hovered ? "#c2e0ff" : "#9cbdda"
                    font.underline: external.hovered
                    elide: Text.ElideMiddle
                }
            }
        }
        MarketAction {
            id: copy
            objectName: "scannerCopy" + line.rowIndex
            visible: !line.header
            enabled: line.valid
            x: (view.compact ? line.width - view.inset : line.marketEnd) - width
            y: external.y - 2
            width: 30
            height: 30
            identity: line.identity
            property string copied: ""
            readonly property bool done: copied === line.url && copiedTimer.running
            Accessible.name: qsTr("Копировать ссылку")
            ToolTip.text: done ? qsTr("Ссылка скопирована") : Accessible.name
            onRequested: {
                if (view.scanner.copyLink(line.url)) {
                    copied = line.url
                    copiedTimer.restart()
                }
            }
            Timer { id: copiedTimer; interval: 1600 }
            contentItem: Item {
                Glyph { anchors.centerIn: parent; visible: !copy.done; name: "link"; ink: "#c5b4c1" }
                Label { anchors.centerIn: parent; visible: copy.done; text: "✓"; color: "#53dfb7"; font.pixelSize: 16 }
            }
        }
        RowLayout {
            id: metrics
            width: view.compact ? line.width - 2 * view.inset : view.wide ? 585 : 430
            x: view.compact ? view.inset : actions.x - view.gap - width
            y: view.compact ? 73 : 0
            height: view.compact ? 62 : line.height
            spacing: view.gap
            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.minimumWidth: 0
                Layout.alignment: view.compact ? Qt.AlignTop : Qt.AlignVCenter
                spacing: 3
                Label {
                    Layout.fillWidth: true
                    visible: line.header || view.compact
                    text: qsTr("Исход")
                    font.pixelSize: view.small ? 11 : 12
                }
                Label {
                    id: outcome
                    Layout.fillWidth: true
                    visible: !line.header
                    text: line.entry.outcome || "—"
                    color: OutcomeStyle.ink(text, "#f4eaf0")
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    ToolTip.visible: outcomeHover.hovered && truncated
                    ToolTip.delay: 450
                    ToolTip.text: text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
                    HoverHandler { id: outcomeHover }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.minimumWidth: 0
                Layout.alignment: view.compact ? Qt.AlignTop : Qt.AlignVCenter
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    visible: line.header || view.compact
                    text: qsTr("Сделки")
                    horizontalAlignment: Text.AlignRight
                    font.pixelSize: view.small ? 11 : 12
                }
                Label {
                    objectName: "scannerTrades" + line.rowIndex
                    Layout.fillWidth: true
                    visible: !line.header
                    text: line.entry.tradeCount >= 0 ? view.format(line.entry.tradeCount) : "—"
                    color: "#f4eaf0"
                    font.family: "Hack"
                    font.pixelSize: view.wide ? 15 : 14
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 10
                    horizontalAlignment: Text.AlignRight
                    ToolTip.visible: tradesHover.hovered
                    ToolTip.delay: 450
                    ToolTip.text: view.tradePeriod
                    HoverHandler { id: tradesHover }
                }
            }
            Quote {
                header: line.header
                title: qsTr("Покупка")
                ink: "#53dfb7"
                cents: line.entry.bid || 0
                size: line.entry.bidSize || 0
            }
            Quote {
                header: line.header
                title: qsTr("Продажа")
                ink: "#ff8899"
                cents: line.entry.ask || 0
                size: line.entry.askSize || 0
            }
            Quote {
                header: line.header
                valueName: "scannerSpread" + line.rowIndex
                centsName: "scannerCents" + line.rowIndex
                title: qsTr("Спред ↓")
                ink: "#f7ca78"
                spread: true
                percent: line.entry.spreadPercent || 0
                cents: line.entry.spread || 0
            }
        }
        Row {
            id: actions
            width: view.allowWindows ? 120 : 78
            height: 32
            x: line.width - view.inset - width
            y: view.compact ? 8 : (line.height - height) / 2
            spacing: 6
            Label {
                visible: line.header
                width: actions.width
                height: actions.height
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Стакан")
            }
            Repeater {
                model: line.header ? 0 : 2
                MarketAction {
                    id: load
                    required property int index
                    objectName: "scanner" + text + line.rowIndex
                    identity: line.identity
                    enabled: line.valid && !!line.entry.asset
                    width: 36
                    height: 32
                    text: index === 0 ? "A" : "B"
                    readonly property color ink: index === 0 ? "#edabc7" : "#90cdff"
                    Accessible.name: qsTr("Открыть в стакане %1").arg(text)
                    ToolTip.text: Accessible.name
                    onRequested: view.openMarket(index, line.url, line.entry.asset)
                    background: Rectangle {
                        radius: 6
                        color: Qt.rgba(load.ink.r, load.ink.g, load.ink.b,
                                       load.down ? 0.30 : load.hovered ? 0.21 : 0.10)
                        border.color: load.visualFocus ? load.ink : "transparent"
                    }
                    contentItem: Label {
                        text: load.text
                        color: load.ink
                        font.pixelSize: 13
                        font.weight: Font.DemiBold
                        horizontalAlignment: Text.AlignHCenter
                    }
                }
            }
            MarketAction {
                id: separate
                objectName: "scannerWindow" + line.rowIndex
                visible: !line.header && view.allowWindows
                identity: line.identity
                enabled: view.allowWindows && view.canOpenWindow && line.valid && !!line.entry.asset
                width: 36
                height: 32
                opacity: enabled ? 1 : 0.4
                Accessible.name: qsTr("Открыть стакан в новом окне")
                ToolTip.text: view.canOpenWindow ? Accessible.name : qsTr("Достигнут лимит окон")
                onRequested: view.openWindow(line.url, line.entry.asset)
                background: Rectangle {
                    radius: 6
                    color: separate.down ? "#4b3b4a" : separate.hovered ? "#3d323d" : "#332e35"
                    border.color: separate.visualFocus ? "#e7c6d6" : "transparent"
                }
                contentItem: Item {
                    Glyph { anchors.centerIn: parent; name: "detach"; ink: "#d8cbd5" }
                }
            }
        }
    }

    RowLayout {
        id: header
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 34
        spacing: view.small ? 6 : 16
        Label {
            objectName: "scannerTitle"
            Layout.minimumWidth: 0
            Layout.fillWidth: true
            text: (view.small ? qsTr("Спред ≤ %1") : qsTr("Топ-10 спредов до %1")).arg(view.limitText)
            color: "#f8eff5"
            font.weight: Font.DemiBold
            font.pixelSize: view.small ? 17 : 21
            ToolTip.visible: titleHover.hovered
            ToolTip.delay: 400
            ToolTip.text: qsTr("Спред в процентах от лучшей цены покупки. Лимит включительно.")
            HoverHandler { id: titleHover }
        }
        Status { visible: !view.compact && !!view.status }
        Label { visible: !view.compact && !!view.timestamp; text: view.timestamp }
        ActionButton {
            objectName: "scannerCopyAll"
            visible: view.rows.length > 0
            glyph: "link"
            text: view.compact ? "" : allCopied.running ? qsTr("Скопировано") : qsTr("Все ссылки")
            hint: allCopied.running ? qsTr("Скопировано") : qsTr("Скопировать все ссылки по порядку")
            ink: allCopied.running ? "#53dfb7" : "#b6d7f4"
            onClicked: if (view.scanner.copyLinks()) allCopied.restart()
            Timer { id: allCopied; interval: 1600 }
        }
        ActionButton {
            objectName: "scannerStart"
            visible: !view.running || view.changed
            enabled: !!view.scanner && view.validDraft
            glyph: "refresh"
            primary: true
            text: view.changed ? qsTr("Применить") : view.dated || view.rows.length ? qsTr("Обновить") : qsTr("Сканировать")
            hint: view.changed ? qsTr("Применить фильтры и начать новый поиск") : ""
            onClicked: view.applyFilters()
        }
        ActionButton {
            objectName: "scannerStop"
            visible: view.running
            glyph: "close"
            text: view.changed && view.compact ? "" : qsTr("Остановить")
            hint: qsTr("Остановить")
            onClicked: view.scanner.stop()
        }
    }

    // Keep the editors mounted above the changing results, including when
    // the tab is first shown after a resize. Only their positions change.
    Item {
        id: filterBar
        objectName: "scannerFilters"
        anchors.top: header.bottom
        anchors.topMargin: view.small ? 7 : 10
        anchors.left: parent.left
        anchors.right: parent.right
        readonly property bool stacked: width < 670
        readonly property int firstColumn: Math.round(width * 0.41)
        readonly property real fieldTop: stacked ? Math.max(spreadLabel.implicitHeight, tradesLabel.implicitHeight) + 4 : 0
        height: Math.max(spreadInput.y + spreadInput.height, filterHint.y + filterHint.height)

        Label {
            id: spreadLabel
            width: filterBar.stacked ? filterBar.firstColumn : implicitWidth
            height: filterBar.stacked ? implicitHeight : spreadInput.height
            text: qsTr("Спред до, %")
            font.pixelSize: 13
        }
        FilterField {
            id: spreadInput
            objectName: "scannerMaxSpread"
            percent: true
            x: filterBar.stacked ? 0 : spreadLabel.width + 12
            width: filterBar.stacked ? filterBar.firstColumn : 112
            Accessible.name: spreadLabel.text
        }
        Label {
            id: tradesLabel
            x: spreadInput.x + spreadInput.width + (filterBar.stacked ? 10 : 18)
            width: filterBar.stacked ? Math.max(0, parent.width - x) : implicitWidth
            height: filterBar.stacked ? implicitHeight : tradesInput.height
            text: qsTr("Мин. сделок за %1 мин").arg(view.scanner ? view.scanner.windowMinutes : 20)
            font.pixelSize: 13
        }
        FilterField {
            id: tradesInput
            objectName: "scannerMinTrades"
            percent: false
            x: tradesLabel.x + (filterBar.stacked ? 0 : tradesLabel.width + 12)
            width: filterBar.stacked ? tradesLabel.width : 92
            Accessible.name: tradesLabel.text
        }
        Label {
            id: filterHint
            x: filterBar.stacked ? 0 : tradesInput.x + tradesInput.width + 12
            y: filterBar.stacked ? tradesInput.y + tradesInput.height + 4 : 0
            width: Math.max(0, parent.width - x)
            height: filterBar.stacked ? implicitHeight : Math.max(implicitHeight, tradesInput.height)
            color: view.validDraft ? "#bbaab7" : "#ff91a3"
            wrapMode: Text.Wrap
            text: !spreadInput.valid ? qsTr("Введите спред от 0,01 до 1 000 000%.")
                : !tradesInput.valid ? qsTr("Введите целое число от 0 до 1 000 000.")
                : qsTr("0 — без фильтра сделок")
        }
    }

    ColumnLayout {
        anchors.top: filterBar.bottom
        anchors.topMargin: spacing
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        spacing: view.small ? 7 : 10
        clip: true
        RowLayout {
            visible: view.compact && !!view.status
            Layout.fillWidth: true
            Status {}
            Item { Layout.fillWidth: true }
            Label { text: view.timestamp }
        }
        Label {
            objectName: "scannerStatus"
            visible: !!view.status && !view.feedFailed
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: {
                if (!view.scanner) return ""
                const gap = "   ·   "
                const filter = (view.changed || !view.filtered) ? view.tradeFilter + (view.small ? "\n" : gap) : ""
                const skipped = view.scanner.skippedTrades ? gap + qsTr("Пропущено сделок %1").arg(view.scanner.skippedTrades) : ""
                if (view.countingTrades)
                    return filter + qsTr("Учтено сделок %1").arg(view.format(view.scanner.fills)) + skipped
                const checked = qsTr("Найдено %1").arg(view.format(view.scanner.discovered))
                    + gap + qsTr("Проверено %1").arg(view.format(view.scanner.scanned))
                const results = qsTr("Подходят %1").arg(view.format(view.scanner.eligible))
                    + (view.scanner.skipped ? gap + qsTr("Без полных данных %1").arg(view.format(view.scanner.skipped)) : "")
                return filter + checked + (view.small && view.scanner.skipped ? "\n" : gap) + results + skipped
            }
        }
        Rectangle {
            id: progress
            visible: view.running
            Layout.fillWidth: true
            Layout.preferredHeight: 3
            color: "#3d323d"
            clip: true
            Rectangle {
                width: parent.width / 4
                height: parent.height
                color: "#dc98b6"
                XAnimator on x {
                    running: progress.visible
                    loops: Animation.Infinite
                    from: -progress.width / 4
                    to: progress.width
                    duration: 1800
                }
            }
        }
        Label {
            objectName: "scannerError"
            visible: !!view.error && !view.feedFailed
            Layout.fillWidth: true
            text: view.error
            font.pixelSize: 13
            wrapMode: Text.Wrap
            color: view.rows.length ? "#f7ca78" : "#ff91a3"
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            radius: 9
            color: "#1d191f"
            border.color: "#403640"
            clip: true
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 1
                spacing: 0
                ResultRow {
                    visible: !view.compact && view.rows.length > 0
                    Layout.fillWidth: true
                    Layout.preferredHeight: 36
                }
                ListView {
                    id: list
                    objectName: "scannerList"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 0
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    model: view.rows.length
                    ScrollBar.vertical: ScrollBar { width: 7 }
                    delegate: Rectangle {
                        id: item
                        required property int index
                        width: list.width
                        height: view.compact ? 145 : Math.max(58, Math.min(80, Math.floor(list.height / 10)))
                        color: hover.hovered ? "#332832" : index % 2 ? "#201c23" : "#29242c"
                        HoverHandler { id: hover }
                        ResultRow {
                            anchors.fill: parent
                            rowIndex: item.index
                            entry: view.rows[item.index] || ({})
                        }
                    }
                }
            }
            ColumnLayout {
                visible: !view.rows.length
                anchors.centerIn: parent
                width: parent.width - 32
                spacing: 10
                Label {
                    objectName: "scannerState"
                    Layout.fillWidth: true
                    color: "#f4eaf0"
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: view.countingTrades ? qsTr("Считаем сделки за %1 минут…").arg(view.scanner.windowMinutes)
                        : view.running ? (view.scanner.discovered ? qsTr("Проверяем стаканы…") : qsTr("Получаем список рынков…"))
                        : view.feedFailed ? qsTr("Не удалось проверить сделки")
                        : view.incomplete ? qsTr("Сканирование не завершено")
                        : view.dated ? qsTr("Подходящих спредов нет") : qsTr("Сканирование рынков Polymarket")
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: view.feedFailed ? view.error
                        : qsTr("Нужны заявки с обеих сторон и положительный спред до %1 включительно.").arg(view.limitText)
                }
                ActionButton {
                    objectName: "scannerSkipTrades"
                    visible: view.feedFailed
                    enabled: spreadInput.valid
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Сканировать без фильтра сделок")
                    primary: true
                    onClicked: view.applyFilters(true)
                }
            }
        }
    }
}
