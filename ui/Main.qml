pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

ApplicationWindow {
    id: win
    required property var languagePrefs
    required property var session
    required property var book
    required property var other
    required property var otherBook
    required property var analytics
    required property var trading
    required property var historyModel
    property var holdingsModel: null
    property var scannerModel: null
    property var windowBooks: null
    property var bookHosts: ({})
    readonly property bool canOpenWindow: !!windowBooks && !pairVisible && windowBooks.count < windowBooks.limit
    readonly property bool dialogVisible: panel.visible || ordersDialog.visible || detail.visible
    property int sectionIndex: 0
    readonly property bool homeActive: sectionIndex === 0
    readonly property bool historyActive: sectionIndex === 1
    readonly property bool scannerActive: sectionIndex === 2
    property bool pairVisible: true
    property bool ticketInOrders: false
    readonly property bool ordersDetached: ordersWindow.visible
    property bool detached: false
    readonly property string connectedWallet: trading.wallet
    property string initialLink: ""
    property string otherLink: ""
    property int currentLeg: 0
    readonly property bool singlePane: width < 760
    readonly property bool fullPanel: width >= 1050 && height >= 590
    readonly property bool shortcutsEnabled: homeActive && !panel.visible && !ordersDialog.visible && !detail.visible
    readonly property var currentPane: currentLeg === 0 ? leftMarket : rightMarket
    readonly property var selected: trading.activeLeg === 1 ? rightMarket
        : trading.activeLeg >= 2 && bookHosts[trading.activeLeg] ? bookHosts[trading.activeLeg].pane : leftMarket

    width: Math.min(1480, Screen.desktopAvailableWidth - 60)
    height: Math.min(920, Screen.desktopAvailableHeight - 80)
    minimumWidth: 380
    minimumHeight: 520
    visibility: Window.Maximized
    color: "#141115"
    title: "PM Arbitrage" + (session.asset ? "   ·   " + session.markets[session.marketIndex] : "")
                          + (pairVisible && other.asset ? "   /   " + other.markets[other.marketIndex] : "")
    font.family: languagePrefs.code === "zh-CN"
        ? (Qt.platform.os === "windows" ? "Microsoft YaHei UI" : Qt.platform.os === "osx" ? "PingFang SC" : "Noto Sans CJK SC")
        : (Qt.platform.os === "windows" ? "Segoe UI" : Qt.platform.os === "osx" ? "Helvetica Neue" : "Noto Sans")
    palette.window: "#251f27"
    palette.windowText: "#f1e8ef"
    palette.text: "#f1e8ef"
    palette.base: "#1f1b21"
    palette.highlight: "#854862"

    function showTrades() {
        if (connectedWallet && !historyModel.address) historyModel.setAddress(connectedWallet)
        if (detached) {
            if (popout.visibility === Window.Minimized) popout.showNormal()
            popout.raise()
            popout.requestActivate()
        } else {
            sectionIndex = 1
            ledger.forceActiveFocus()
        }
    }
    function showScanner() {
        sectionIndex = 2
        scannerPage.forceActiveFocus()
        if (scannerModel && !scannerModel.running && !(Number(scannerModel.updatedAt) > 0))
            scannerModel.start()
    }
    function loadScanned(leg, url, asset) {
        if (!asset || !url || (leg !== 0 && leg !== 1)) return
        if (leg === 1) pairVisible = true
        sectionIndex = 0
        currentLeg = leg
        currentPane.forceActiveFocus()
        currentPane.session.openAsset(url, asset)
    }
    function newBookWindow(url, asset) {
        if (!canOpenWindow || dialogVisible) return
        const entry = windowBooks.create(url, asset)
        if (!entry.session) return
        const host = bookFactory.createObject(win, { entry: entry, initial: url })
        if (!host) {
            windowBooks.release(entry.leg, null)
            return
        }
        const hosts = Object.assign({}, bookHosts)
        hosts[entry.leg] = host
        bookHosts = hosts
        syncOrderList()
    }
    function retireWindow(host) {
        const leg = host.entry.leg
        if (trading.activeLeg === leg && !ticketInOrders) {
            if (panel.visible && panel.busy) return false
            if (ordersDialog.visible) ordersDialog.close()
            if (panel.visible) panel.close()
        }
        if (!windowBooks.release(leg, host)) return false
        const hosts = Object.assign({}, bookHosts)
        delete hosts[leg]
        bookHosts = hosts
        syncOrderList()
        host.destroy()
        return true
    }
    Component {
        id: bookFactory
        ApplicationWindow {
            id: host
            required property var entry
            required property string initial
            Component.onCompleted: {
                detachedPane.displayLink(initial || entry.session.activeLink)
                show()
                requestActivate()
                if (!initial && !entry.session.activeLink) detachedPane.focusLink()
            }
            readonly property alias pane: detachedPane
            objectName: "bookWindow" + entry.leg
            transientParent: null
            flags: Qt.Window
            title: qsTr("Стакан №%1").arg(entry.leg - 1) + (entry.session.asset
                ? "   ·   " + entry.session.markets[entry.session.marketIndex] + "   ·   "
                  + entry.session.outcomes[entry.session.outcomeIndex] : "   ·   PM Arbitrage")
            width: Math.min(524, Screen.desktopAvailableWidth - 48)
            height: Math.min(780, Screen.desktopAvailableHeight - 80)
            minimumWidth: 380
            minimumHeight: 520
            color: win.color
            font: win.font
            palette: win.palette
            onClosing: close => { close.accepted = win.retireWindow(host) }
            Shortcut {
                enabled: !win.dialogVisible
                sequence: "Ctrl+L"
                onActivated: detachedPane.focusLink()
            }
            Shortcut {
                enabled: !win.dialogVisible
                sequence: "Ctrl+R"
                onActivated: detachedPane.reload()
            }
            Shortcut {
                enabled: !win.dialogVisible && !detachedPane.editing
                sequences: [StandardKey.Paste]
                onActivated: detachedPane.pasteLink()
            }
            MarketPane {
                id: detachedPane
                objectName: "windowMarket" + leg
                anchors.fill: parent
                anchors.margins: host.width < 440 ? 10 : 14
                leg: host.entry.leg
                session: host.entry.session
                book: host.entry.book
                trading: win.trading
                holdingsModel: win.holdingsModel
                pickerHeight: naturalHeight
                enabled: !win.dialogVisible || (!win.ticketInOrders && win.trading.activeLeg === leg)
                onPairPasted: (first, second) => openLink(first)
                onOrderRequested: (side, cents) => win.order(leg, side, cents)
                onOrdersRequested: win.showOrders(leg)
            }
        }
    }
    function detachHistory() {
        detached = true
        sectionIndex = 0
        popout.show()
        showTrades()
    }
    function dockHistory() {
        detached = false
        popout.hide()
        // A separate window can receive clicks even while a ticket is modal.
        // Keep its order list and quoted market intact until the ticket closes.
        if (!panel.visible && !ordersDialog.visible && !detail.visible) sectionIndex = 1
        if (win.visibility === Window.Minimized) win.showNormal()
        win.raise()
        win.requestActivate()
        if (historyActive) ledger.forceActiveFocus()
    }
    onConnectedWalletChanged: {
        if (historyModel) historyModel.setAddress((historyActive || detached) ? connectedWallet : "")
    }
    function togglePair() {
        pairVisible = !pairVisible
        if (!pairVisible) {
            currentLeg = 0
            trading.selectLeg(0)
            if (rightMarket.editing) leftMarket.forceActiveFocus()
        }
    }
    function focusMarket(leg) {
        if (leg === 1) pairVisible = true
        currentLeg = leg
        currentPane.focusLink()
    }
    function openPair(first, second) {
        pairVisible = true
        leftMarket.openLink(first)
        rightMarket.openLink(second)
    }
    function order(leg, side, cents) {
        if (!dialogVisible && trading.selectLeg(leg)) panel.order(side, cents)
    }
    function showOrders(leg) {
        if (dialogVisible || !trading.selectLeg(leg)) return
        trading.refresh()
        ordersDialog.open()
    }
    function syncOrderList() {
        // Closing the separate list must not invalidate an open local draft.
        if (!panel.visible && !ordersDialog.visible)
            trading.allOrders = ordersWindow.visible || (!!windowBooks && windowBooks.count > 0)
    }
    function detachOrders() {
        ordersDialog.close()
        if (ordersWindow.visibility === Window.Minimized) ordersWindow.showNormal()
        else ordersWindow.show()
        ordersWindow.raise()
        ordersWindow.requestActivate()
    }
    function dockOrders() {
        ordersWindow.hide()
        const host = bookHosts[trading.activeLeg]
        if (host) {
            if (host.visibility === Window.Minimized) host.showNormal()
            host.raise()
            host.requestActivate()
            if (connectedWallet && host.pane.session.asset) showOrders(trading.activeLeg)
            return
        }
        sectionIndex = 0
        if (win.visibility === Window.Minimized) win.showNormal()
        win.raise()
        win.requestActivate()
        const leg = pairVisible && trading.activeLeg === 1 && other.asset ? 1 : 0
        if (singlePane) currentLeg = leg
        if (connectedWallet && (leg === 1 ? other.asset : session.asset)) showOrders(leg)
    }
    Component.onCompleted: {
        if (initialLink) leftMarket.openLink(initialLink)
        if (otherLink) rightMarket.openLink(otherLink)
        if (!initialLink) focusMarket(0)
        else if (!otherLink && !singlePane) focusMarket(1)
    }
    onClosing: close => {
        if (["place", "cancel", "replace"].includes(trading.task)
                || (trading.activeLeg >= 2 && !ticketInOrders && panel.visible && panel.busy))
            close.accepted = false
        else {
            for (const id of Object.keys(bookHosts)) bookHosts[id].close()
            popout.hide()
            ordersWindow.hide()
        }
    }
    ApplicationWindow {
        id: ordersWindow
        objectName: "ordersWindow"
        title: qsTr("Текущие заявки") + " · PM Arbitrage"
        transientParent: null
        flags: Qt.Window
        width: Math.min(1150, Screen.desktopAvailableWidth - 64)
        height: Math.min(690, Screen.desktopAvailableHeight - 80)
        minimumWidth: 380
        minimumHeight: 470
        color: win.color
        font: win.font
        palette: win.palette
        onVisibleChanged: win.syncOrderList()
        onClosing: close => {
            if (win.ticketInOrders && panel.visible) {
                if (panel.busy) close.accepted = false
                else panel.close()
            }
        }
        Shortcut {
            sequence: "Ctrl+R"
            enabled: ordersWindow.visible && currentOrders.enabled && !!win.connectedWallet && !win.trading.task
            onActivated: win.trading.refresh()
        }
        CurrentOrders {
            id: currentOrders
            objectName: "currentOrders"
            anchors.fill: parent
            anchors.margins: ordersWindow.width < 578 ? 10 : 14
            enabled: !panel.visible && !ordersDialog.visible && !detail.visible
            trading: win.trading
            session: win.session
            other: win.other
            onToggleWindow: win.dockOrders()
            onSettingsRequested: {
                win.ticketInOrders = true
                panel.settings()
            }
            onEditRequested: order => {
                win.ticketInOrders = true
                panel.editOrder(order, false, true)
                if (!panel.visible) win.ticketInOrders = false
            }
            onCancelRequested: order => {
                win.ticketInOrders = true
                panel.withdraw(order, false, true)
                if (!panel.visible) win.ticketInOrders = false
            }
        }
    }
    ApplicationWindow {
        id: popout
        objectName: "historyWindow"
        title: qsTr("Мои сделки") + " · PM Arbitrage"
        transientParent: null
        flags: Qt.Window
        width: Math.min(1010, Screen.desktopAvailableWidth - 64)
        height: Math.min(720, Screen.desktopAvailableHeight - 80)
        minimumWidth: 380
        minimumHeight: 470
        color: win.color
        font: win.font
        palette: win.palette
        onClosing: win.detached = false
    }
    TradeLedger {
        id: ledger
        objectName: "tradeLedger"
        parent: win.detached ? popout.contentItem : historyHost
        anchors.fill: parent
        anchors.margins: win.detached ? 14 : 0
        historyModel: win.historyModel
        connectedWallet: win.connectedWallet
        detached: win.detached
        active: win.historyActive || win.detached
        onToggleWindow: {
            if (win.detached) win.dockHistory()
            else win.detachHistory()
        }
    }
    Shortcut {
        enabled: win.shortcutsEnabled
        sequence: "Ctrl+L"
        onActivated: win.currentPane.focusLink()
    }
    Shortcut { enabled: win.shortcutsEnabled; sequence: "Ctrl+1"; onActivated: win.focusMarket(0) }
    Shortcut { enabled: win.shortcutsEnabled; sequence: "Ctrl+2"; onActivated: win.focusMarket(1) }
    Shortcut {
        sequences: [StandardKey.Paste]
        enabled: win.shortcutsEnabled && !leftMarket.editing && !rightMarket.editing
        onActivated: win.currentPane.pasteLink()
    }
    Shortcut {
        enabled: win.shortcutsEnabled
        sequence: "Ctrl+R"
        onActivated: win.currentPane.reload()
    }
    MovablePopup {
        id: ordersDialog
        parent: win.selected.popupLayer
        dragHandle: ordersPanel.dragHandle
        gripName: "myOrdersGrip"
        onClosed: win.syncOrderList()
        width: Math.min(480, parent.width - 26)
        height: Math.min(610, parent.height - 30)
        modal: true
        focus: true
        padding: 0
        background: Item {}
        Overlay.modal: Rectangle { color: "#550a080b" }
        contentItem: OrdersPanel {
            id: ordersPanel
            onDetachRequested: win.detachOrders()
            trading: win.trading
            session: win.selected.session
            book: win.selected.book
            onDismissed: ordersDialog.close()
            onSettingsRequested: { ordersDialog.close(); panel.settings() }
            onEditRequested: order => { ordersDialog.close(); panel.editOrder(order, false) }
            onCancelRequested: order => { ordersDialog.close(); panel.withdraw(order, false) }
        }
    }
    TradePanel {
        id: panel
        parent: win.ticketInOrders ? currentOrders.Overlay.overlay : win.selected.popupLayer
        onClosed: {
            win.ticketInOrders = false
            win.syncOrderList()
        }
        languagePrefs: win.languagePrefs
        session: win.selected.session
        book: panel.editBook || win.selected.book
        trading: win.trading
    }
    Popup {
        id: detail
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(355, parent.width - 26)
        height: Math.min(770, parent.height - 18)
        modal: true
        focus: true
        padding: 0
        background: Item {}
        Overlay.modal: Rectangle { color: "#b00a080b" }
        contentItem: ColumnLayout {
            spacing: 2
            ActionButton {
                Layout.alignment: Qt.AlignRight
                glyph: "close"
                hint: qsTr("Закрыть")
                onClicked: detail.close()
            }
            PairPanel {
                stats: win.analytics
                Layout.fillWidth: true
                Layout.fillHeight: true
            }
        }
    }

    ColumnLayout {
        id: mainLayout
        enabled: !(win.ticketInOrders && panel.visible)
            && !(win.trading.activeLeg >= 2 && (ordersDialog.visible || panel.visible))
        anchors.fill: parent
        anchors.margins: win.fullPanel ? 18 : 10
        anchors.topMargin: 7
        anchors.bottomMargin: 10
        spacing: win.singlePane ? 6 : 9
        RowLayout {
            Layout.fillWidth: true
            spacing: win.width < 550 ? 4 : 10
            Text {
                objectName: "appVersion"
                visible: !win.singlePane
                text: "v" + Qt.application.version
                font.pixelSize: 12
                font.family: "Hack"
                color: "#a2909c"
            }
            Segments {
                objectName: "section"
                Layout.preferredWidth: win.width < 470 ? 235 : win.width < 640 ? 272 : 318
                labels: [qsTr("Главная"), qsTr("Мои сделки"), qsTr("Сканер")]
                current: win.sectionIndex
                onPicked: index => {
                    if (index === 0) win.sectionIndex = 0
                    else if (index === 1) win.showTrades()
                    else win.showScanner()
                }
            }
            ActionButton {
                objectName: "popoutButton"
                visible: win.historyActive || win.detached
                glyph: win.detached ? "dock" : "detach"
                hint: win.detached ? qsTr("Вернуть во вкладку") : qsTr("Открыть сделки в отдельном окне")
                onClicked: {
                    if (win.detached) win.dockHistory()
                    else win.detachHistory()
                }
            }
            Item { Layout.fillWidth: true }
            Text {
                id: balanceLabel
                objectName: "balanceLabel"
                visible: win.width >= 570
                Layout.minimumWidth: 0
                Layout.maximumWidth: Math.max(130, win.width - 220)
                color: win.trading.balance ? "#f4eaf0" : "#bbaab6"
                font.pixelSize: win.singlePane ? 12 : 14
                font.weight: Font.Medium
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                elide: Text.ElideRight
                readonly property string funds: {
                    if (!win.trading.balance) return "—"
                    const parts = win.trading.balance.split(".")
                    const fraction = (parts[1] || "").replace(/0+$/, "").padEnd(2, "0")
                    return parts[0].replace(/\B(?=(\d{3})+(?!\d))/g, " ") + qsTr(",") + fraction
                }
                text: win.trading.wallet ? (win.width < 570 ? "" : qsTr("Баланс  ")) + funds + " pUSD" : qsTr("Только просмотр")
            }
            ActionButton {
                objectName: "pairVisibility"
                visible: win.homeActive
                glyph: win.pairVisible ? "eye" : "eyeOff"
                ink: win.pairVisible ? "#cbc0ca" : "#f1b3cd"
                hint: win.pairVisible ? qsTr("Скрыть второй стакан и корреляцию") : qsTr("Показать второй стакан и корреляцию")
                onClicked: win.togglePair()
            }
            ActionButton {
                objectName: "settingsButton"
                glyph: "settings"
                hint: qsTr("Настройки и заявки")
                ink: win.trading.wallet ? "#47deb2" : "#cbc0ca"
                onClicked: {
                    if (win.trading.activeLeg < 2 || win.trading.selectLeg(0)) panel.settings()
                }
                Rectangle {
                    anchors.top: parent.top
                    anchors.right: parent.right
                    width: 7; height: 7; radius: 4
                    visible: win.trading.uncertain || (!win.trading.success && !!win.trading.message)
                    color: "#ffb66c"
                }
            }
        }
        Text {
            visible: win.width < 570 && !!win.trading.wallet
            Layout.alignment: Qt.AlignRight
            text: qsTr("Баланс  ") + balanceLabel.text
            font.pixelSize: 12
            color: balanceLabel.color
        }
        Rectangle { Layout.fillWidth: true; color: "#3d323b"; implicitHeight: 1 }

        SpreadScanner {
            id: scannerPage
            objectName: "scannerPage"
            visible: win.scannerActive
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 0
            Layout.minimumHeight: 0
            scanner: win.scannerModel
            allowWindows: !!win.windowBooks && !win.pairVisible
            canOpenWindow: win.canOpenWindow
            onOpenWindow: (url, asset) => win.newBookWindow(url, asset)
            onOpenMarket: (leg, url, asset) => win.loadScanned(leg, url, asset)
        }
        Item {
            id: historyHost
            visible: win.historyActive
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
        AbstractButton {
            id: summary
            objectName: "summary"
            visible: win.homeActive && win.pairVisible && !win.fullPanel
            Layout.fillWidth: true
            Layout.preferredHeight: 58
            hoverEnabled: true
            Accessible.name: qsTr("Параметры пары")
            onClicked: detail.open()
            background: Rectangle {
                radius: 8
                color: summary.hovered ? "#2e252f" : "#211c23"
                border.color: "#463844"
            }
            contentItem: RowLayout {
                spacing: 0
                Repeater {
                    model: [qsTr("Лог-спред"), qsTr("Текущая") + " · " + win.analytics.minutes + qsTr("м"),
                            qsTr("История") + " · " + win.analytics.days + qsTr("д")]
                    Column {
                        id: metric
                        required property int index
                        required property string modelData
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: 1
                        readonly property real value: [win.analytics.spread, win.analytics.live, win.analytics.historical][index]
                        Text {
                            width: parent.width
                            text: metric.modelData
                            font.pixelSize: 12
                            fontSizeMode: Text.HorizontalFit
                            minimumPixelSize: 9
                            color: "#d0bfcc"
                            horizontalAlignment: Text.AlignHCenter
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            font.pixelSize: 16
                            font.family: "Hack"
                            color: metric.index === 0 ? "#fac983" : "#f4edf1"
                            text: pairPanel.number(metric.value, metric.index ? 3 : 5)
                        }
                    }
                }
                Glyph { name: "open"; Layout.rightMargin: 9 }
            }
        }
        Segments {
            objectName: "legTab"
            visible: win.homeActive && win.pairVisible && win.singlePane
            Layout.fillWidth: true
            labels: [qsTr("Инструмент %1").arg("A"), qsTr("Инструмент %1").arg("B")]
            current: win.currentLeg
            onPicked: index => win.focusMarket(index)
        }

        RowLayout {
            visible: win.homeActive
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            spacing: win.fullPanel ? 15 : 10
            MarketPane {
                id: leftMarket
                objectName: "leftMarket"
                leg: 0
                windowButton: !!win.windowBooks && !win.pairVisible
                windowCount: win.windowBooks ? win.windowBooks.count : 0
                windowLimit: win.windowBooks ? win.windowBooks.limit : 30
                onWindowRequested: win.newBookWindow("", "")
                visible: !win.pairVisible || !win.singlePane || win.currentLeg === 0
                session: win.session
                book: win.book
                trading: win.trading
                holdingsModel: win.holdingsModel
                pickerHeight: win.singlePane || !win.pairVisible ? naturalHeight : Math.max(naturalHeight, rightMarket.naturalHeight)
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.minimumWidth: 0
                Layout.fillHeight: true
                Layout.minimumHeight: 0
                onInteracted: win.currentLeg = 0
                onPairPasted: (first, second) => win.openPair(first, second)
                onOrderRequested: (side, cents) => win.order(leg, side, cents)
                onOrdersRequested: win.showOrders(leg)
            }
            PairPanel {
                id: pairPanel
                visible: win.pairVisible && win.fullPanel
                Layout.preferredWidth: Math.max(255, Math.min(325, win.width * 0.21))
                Layout.fillHeight: true
                Layout.minimumHeight: 0
                stats: win.analytics
            }
            MarketPane {
                id: rightMarket
                objectName: "rightMarket"
                leg: 1
                visible: win.pairVisible && (!win.singlePane || win.currentLeg === 1)
                session: win.other
                book: win.otherBook
                trading: win.trading
                holdingsModel: win.holdingsModel
                pickerHeight: win.singlePane || !win.pairVisible ? naturalHeight : Math.max(naturalHeight, leftMarket.naturalHeight)
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.minimumWidth: 0
                Layout.fillHeight: true
                Layout.minimumHeight: 0
                onInteracted: win.currentLeg = 1
                onPairPasted: (first, second) => win.openPair(first, second)
                onOrderRequested: (side, cents) => win.order(leg, side, cents)
                onOrdersRequested: win.showOrders(leg)
            }
        }
    }
}
