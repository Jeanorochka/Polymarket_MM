pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

ColumnLayout {
    id: view
    required property var session
    required property var book
    required property var trading
    required property var holdingsModel
    required property int leg
    required property real pickerHeight
    readonly property real naturalHeight: activeMarket ? picker.implicitHeight : 0
    readonly property bool activeMarket: session.marketIndex >= 0
    readonly property string letter: leg === 0 ? "A" : leg === 1 ? "B" : "№" + (leg - 1)
    readonly property Item popupLayer: Overlay.overlay
    property bool windowButton: false
    property int windowCount: 0
    property int windowLimit: 30
    readonly property string stateName: session.loading ? "loading" : book.state
    readonly property bool editing: link.activeFocus
    readonly property color accent: leg ? "#90cdff" : "#edabc7"
    readonly property bool narrow: width < 510
    signal interacted()
    signal pairPasted(string first, string second)
    signal orderRequested(string side, real cents)
    signal ordersRequested()
    signal windowRequested()
    spacing: 9

    function focusLink() {
        link.forceActiveFocus()
        link.selectAll()
    }
    function displayLink(url) {
        link.text = url
        link.cursorPosition = 0
    }
    function submit() {
        const input = link.text.trim()
        if (!input) { focusLink(); return }
        link.text = input
        view.forceActiveFocus()
        link.cursorPosition = 0
        link.deselect()
        session.open(input)
    }
    function openLink(url) {
        link.text = url
        if (url) submit()
    }
    function pasteLink() {
        focusLink()
        if (!link.canPaste) return
        link.paste()
        if (link.selectedText || !link.acceptableInput) return
        const parts = link.text.trim().split(/\s+/)
        const market = /^(?:https?:\/\/)?(?:www\.)?polymarket\.com\/\S+$/i
        if (parts.length === 2 && market.test(parts[0]) && market.test(parts[1])) {
            pairPasted(parts[0], parts[1])
            return
        }
        submit()
    }
    function revert() {
        session.cancel()
        link.text = session.activeLink
        link.cursorPosition = 0
        if (activeMarket) view.forceActiveFocus()
        else focusLink()
    }
    function reload() {
        if (activeMarket && link.text === session.activeLink)
            session.reconnect()
        else submit()
    }
    Connections {
        target: view.session
        function onSelectionChanged() {
            if (!view.session.loading && link.text !== view.session.activeLink) {
                link.text = view.session.activeLink
                link.cursorPosition = 0
            }
        }
    }
    TapHandler {
        onPressedChanged: if (pressed) view.interacted()
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 5
        Text {
            text: qsTr("Инструмент %1").arg(view.letter)
            font.weight: Font.DemiBold
            font.pixelSize: 16
            color: view.accent
        }
        Item { Layout.fillWidth: true }
        Rectangle {
            objectName: "streamStatus"
            implicitWidth: 7
            implicitHeight: 7
            radius: 4
            color: view.stateName === "live" ? "#44dea6" : view.stateName === "idle" ? "#9d909d"
                 : view.stateName === "error" ? "#ff8392" : "#f1bd68"
        }
        Text {
            Layout.minimumWidth: 0
            Layout.maximumWidth: Math.max(65, view.width - (view.windowButton ? 264 : 178))
            elide: Text.ElideRight
            font.pixelSize: 12
            color: "#c5b4c1"
            text: view.stateName === "live" ? qsTr("Онлайн")
                 : view.stateName === "idle" ? qsTr("Нет рынка")
                 : view.stateName === "loading" ? qsTr("Ищем рынок…")
                 : view.stateName === "polling" ? "HTTP" : qsTranslate("Backend", view.book.message)
        }
        ActionButton {
            glyph: "refresh"
            Layout.preferredHeight: 28
            Layout.preferredWidth: 28
            enabled: view.activeMarket && !view.session.loading
            hint: qsTr("Обновить стакан  ·  Ctrl+R")
            onClicked: view.session.reconnect()
        }
        ActionButton {
            objectName: "newBookWindow"
            visible: view.windowButton
            enabled: view.windowCount < view.windowLimit && !view.session.loading
            glyph: "detach"
            text: view.windowCount + "/" + view.windowLimit
            hint: view.windowCount >= view.windowLimit ? qsTr("Достигнут лимит окон")
                : qsTr("Открыть стакан в новом окне")
            Layout.preferredHeight: 28
            Layout.preferredWidth: 80
            ink: "#ebbad0"
            onClicked: view.windowRequested()
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Item {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredHeight: 42
            TextField {
                id: link
                objectName: view.leg === 0 ? "marketUrl" : "marketUrl" + view.letter
                anchors.fill: parent
                leftPadding: 36
                rightPadding: clearButton.visible ? 36 : 10
                placeholderText: qsTr("Ссылка на Polymarket")
                placeholderTextColor: "#a696a3"
                color: "#eae1e8"
                font.pixelSize: 14
                maximumLength: 4096
                validator: RegularExpressionValidator {
                    regularExpression: /\s*(?:https?:\/\/|(?:www\.)?polymarket\.com\/)[\s\S]*/i
                }
                selectByMouse: true
                clip: true
                Accessible.name: qsTr("Ссылка на Polymarket") + " " + view.letter
                Keys.priority: Keys.BeforeItem
                Keys.onPressed: event => {
                    if (event.matches(StandardKey.Paste)) {
                        event.accepted = true
                        view.pasteLink()
                    } else if (event.key === Qt.Key_Escape) {
                        event.accepted = true
                        view.revert()
                    }
                }
                onActiveFocusChanged: if (activeFocus) view.interacted()
                onAccepted: view.submit()
                onTextEdited: {
                    if (view.session.loading || view.session.error) view.session.cancel()
                }
                background: Rectangle {
                    radius: 8
                    color: "#211c22"
                    border.color: view.session.error ? "#de7382" : link.activeFocus ? view.accent : "#433743"
                    Glyph { anchors.left: parent.left; anchors.leftMargin: 10; anchors.verticalCenter: parent.verticalCenter; name: "link" }
                }
            }
            ActionButton {
                id: clearButton
                objectName: "clear" + view.letter
                anchors.right: parent.right
                anchors.rightMargin: 3
                anchors.verticalCenter: parent.verticalCenter
                glyph: "close"
                hint: qsTr("Закрыть стакан")
                visible: link.text.length > 0 || view.activeMarket
                onClicked: { view.session.close(); link.clear(); link.forceActiveFocus() }
            }
        }
        ActionButton {
            objectName: "submitButton" + view.letter
            Layout.preferredHeight: 42
            Layout.preferredWidth: view.narrow ? 44 : 128
            primary: true
            readonly property bool pasteMode: !link.text.trim()
            hint: view.session.loading ? qsTr("Отмена") : pasteMode ? qsTr("Вставить") : qsTr("Открыть")
            text: view.narrow ? "" : hint
            glyph: view.session.loading ? "close" : pasteMode ? "paste" : "open"
            onClicked: {
                if (view.session.loading) view.revert()
                else if (pasteMode) view.pasteLink()
                else view.submit()
            }
        }
    }
    Rectangle {
        visible: !!view.session.error
        Layout.fillWidth: true
        implicitHeight: Math.max(34, errorLabel.implicitHeight + 14)
        radius: 7
        color: "#311e2a"
        Text {
            id: errorLabel
            objectName: "openError"
            anchors { left: parent.left; leftMargin: 10; right: dismiss.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
            color: "#ffafba"
            font.pixelSize: 13
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: qsTranslate("Backend", view.session.error) + (view.activeMarket ? qsTr(" Открыт предыдущий стакан.") : "")
        }
        ActionButton {
            id: dismiss
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            glyph: "close"
            hint: qsTr("Закрыть")
            onClicked: view.revert()
        }
    }
    StartPanel {
        visible: !view.activeMarket
        loading: view.session.loading
        letter: view.letter
        Layout.fillWidth: true
        Layout.fillHeight: true
    }
    Item {
        visible: view.activeMarket
        Layout.fillWidth: true
        Layout.preferredHeight: view.pickerHeight
        MarketPicker {
            id: picker
            anchors.bottom: parent.bottom
            width: parent.width
            session: view.session
            compact: width < 620
        }
    }
    Item {
        id: workspace
        visible: view.activeMarket
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumWidth: 0
        Layout.minimumHeight: 0
        // Reflow the same two views when the eye toggles or the window shrinks.
        // Selection, scroll position and a paused tape stay with their market.
        readonly property int gap: width < 550 ? 6 : width < 800 ? 10 : 16
        readonly property int tapeWidth: tape.collapsed ? 32 :
            Math.max(204, Math.min(370, Math.round(width * (width < 800 ? 0.408 : 0.35))))
        readonly property int tapeHeight: tape.collapsed ? 34 : height < 264 ? 59 :
            Math.max(82, Math.min(235, Math.round(height * 0.38), height - 196))

        Book {
            objectName: "book" + view.letter
            width: Math.max(0, workspace.width - (tape.sideDock ? workspace.tapeWidth + workspace.gap : 0))
            height: Math.max(0, workspace.height - (tape.sideDock ? 0 : workspace.tapeHeight + workspace.gap))
            book: view.book
            trading: view.trading
            holdingsModel: view.holdingsModel
            leg: view.leg
            compact: width < 560
            onLevelChosen: (side, cents) => {
                if (view.session.error || link.text !== view.session.activeLink) view.revert()
                else if (!view.session.loading) view.orderRequested(side, cents)
            }
            onOrdersRequested: view.ordersRequested()
        }
        TradeTape {
            id: tape
            objectName: "tradeTape"
            book: view.book
            accent: view.accent
            caption: view.letter + " · " + (view.session.outcomes[view.session.outcomeIndex] || "")
            sideDock: workspace.width >= 462
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            width: sideDock ? workspace.tapeWidth : workspace.width
            height: sideDock ? workspace.height : workspace.tapeHeight
        }
    }
}
