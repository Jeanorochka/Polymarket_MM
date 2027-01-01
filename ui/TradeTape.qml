pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes

Rectangle {
    id: tape
    required property var book
    property string caption: ""
    property color accent: "#edabc7"
    property bool sideDock: true
    property bool collapsed: false
    property var frozen: null
    property bool reading: false
    readonly property bool paused: frozen !== null
    readonly property bool slim: width < 255
    readonly property bool shortPanel: !sideDock && height < 180
    readonly property bool oneLine: !sideDock && height < 80
    readonly property int pad: slim ? 7 : width < 330 ? 12 : 16
    readonly property int fontSize: width < 305 ? 12 : 13
    readonly property int rowHeight: shortPanel ? 20 : slim ? 22 : 24
    readonly property int qtyEdge: Math.round(width * (slim ? 0.608 : 0.565))
    readonly property int headerHeight: collapsed || shortPanel ? 34 : 41
    readonly property bool offline: book.state !== "live"
    readonly property var rows: !visible || collapsed ? [] : paused ? frozen : book.tape
    implicitWidth: 280
    implicitHeight: 210
    radius: 9
    color: "#1e1a20"
    border.color: "#493c48"
    clip: true

    function quantity(n) {
        if (n > 0 && n < 0.000001) return qsTr("<0,000001")
        const parts = n.toFixed(6).split(".")
        const fraction = (parts[1] || "").replace(/0+$/, "")
        return parts[0].replace(/\B(?=(\d{3})+(?!\d))/g, " ") + (fraction ? qsTr(",") + fraction : "")
    }
    function price(n) {
        const cents = n * 100
        const fixed = cents.toFixed(6).replace(/\.?0+$/, "")
        const digits = fixed.includes(".") ? fixed.split(".")[1].length : 0
        return cents.toFixed(Math.max(digits, book.priceDecimals)).replace(".", qsTr(","))
    }
    function freeze(scrolling) {
        // Copy values on pause. A QML sequence referring to the C++ property
        // itself would keep changing while someone reads an older print.
        frozen = book.tape.slice()
        reading = scrolling
    }
    function resume() {
        reading = false
        frozen = null
        prints.positionViewAtBeginning()
    }
    Connections {
        target: tape.book
        function onTokenIdChanged() { tape.resume() }
    }

    component Tool: AbstractButton {
        id: action
        required property string hint
        property string path: ""
        property int angle: 0
        width: 28
        height: 28
        hoverEnabled: true
        Accessible.name: hint
        ToolTip.visible: hovered
        ToolTip.text: hint
        ToolTip.delay: 450
        background: Rectangle {
            radius: 6
            color: action.down ? "#4b3a48" : action.hovered || action.visualFocus ? "#362c36" : "transparent"
        }
        contentItem: Item {
            Shape {
                anchors.centerIn: parent
                width: 18
                height: 18
                rotation: action.angle
                ShapePath {
                    fillColor: "transparent"
                    strokeColor: action.hovered ? "#ffffff" : "#cdbcca"
                    strokeWidth: 1.65
                    capStyle: ShapePath.RoundCap
                    joinStyle: ShapePath.RoundJoin
                    PathSvg { path: action.path }
                }
            }
        }
    }

    Item {
        width: parent.width
        height: tape.headerHeight
        Text {
            id: title
            visible: !tape.collapsed || !tape.sideDock
            x: tape.pad
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Лента сделок")
            font.pixelSize: tape.slim || tape.shortPanel ? 13 : tape.caption ? 15 : 16
            font.weight: Font.DemiBold
            color: "#f7eff5"
        }
        Text {
            x: title.x + title.width + (tape.slim ? 5 : 10)
            anchors.baseline: title.baseline
            width: Math.max(0, pauseButton.x - x - 3)
            visible: !tape.collapsed
            text: tape.paused ? qsTr("Пауза") : tape.offline && prints.count ? qsTr("Нет потока") : tape.caption
            font.pixelSize: tape.slim ? 11 : 13
            color: tape.paused || tape.offline ? "#f7ca78" : tape.accent
            font.weight: Font.Medium
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 10
            textFormat: Text.PlainText
            elide: Text.ElideRight
        }
        Tool {
            id: pauseButton
            objectName: "tapePause"
            anchors.right: toggle.left
            anchors.rightMargin: tape.slim ? 0 : 2
            anchors.verticalCenter: parent.verticalCenter
            visible: !tape.collapsed
            hint: tape.paused ? qsTr("К последним сделкам") : qsTr("Приостановить ленту")
            path: tape.paused ? "M5 3.5L14 9L5 14.5Z" : "M6.5 4.5V13.5 M11.5 4.5V13.5"
            onClicked: tape.paused ? tape.resume() : tape.freeze(false)
        }
        Tool {
            id: toggle
            objectName: "tapeToggle"
            anchors.right: parent.right
            anchors.rightMargin: tape.collapsed && tape.sideDock ? 2 : Math.max(1, tape.pad - 7)
            anchors.verticalCenter: parent.verticalCenter
            hint: tape.collapsed ? qsTr("Развернуть ленту") : qsTr("Свернуть ленту")
            path: "M4 7L9 12L14 7"
            angle: (tape.sideDock ? -90 : 0) + (tape.collapsed ? 180 : 0)
            onClicked: tape.collapsed = !tape.collapsed
        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: Math.max(0, parent.width - 2)
            x: 1
            height: 1
            visible: !tape.collapsed
            color: "#3d343d"
        }
    }
    AbstractButton {
        visible: tape.collapsed && tape.sideDock
        anchors.fill: parent
        anchors.topMargin: tape.headerHeight
        Accessible.name: qsTr("Развернуть ленту")
        onClicked: tape.collapsed = false
        contentItem: Item {
            Text {
                anchors.centerIn: parent
                rotation: -90
                text: qsTr("Лента сделок")
                font.pixelSize: 13
                color: "#ddcdda"
            }
        }
        background: Item {}
    }

    Item {
        id: labels
        y: tape.headerHeight
        width: parent.width
        height: tape.oneLine ? 0 : tape.shortPanel ? 21 : 26
        visible: !tape.collapsed && !tape.oneLine
        component Header: Text {
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            color: "#c1b3c0"
            font.pixelSize: tape.slim ? 11 : 12
            font.weight: Font.Medium
        }
        Header { x: tape.pad; text: qsTr("Цена, ¢") }
        Header { x: tape.qtyEdge - width; text: qsTr("Объём, шт.") }
        Header { x: parent.width - tape.pad - width; text: qsTr("Время") }
    }

    ListView {
        id: prints
        objectName: "tapeList"
        visible: !tape.collapsed
        anchors.top: labels.bottom
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottomMargin: 5
        anchors.leftMargin: 1
        anchors.rightMargin: 1
        clip: true
        pixelAligned: true
        boundsBehavior: Flickable.StopAtBounds
        snapMode: ListView.SnapToItem
        ScrollBar.vertical: ScrollBar {
            width: 6
            policy: ScrollBar.AsNeeded
            onPressedChanged: if (pressed && !tape.paused) tape.freeze(true)
        }
        // Keep delegates alive at fixed indices while the newest values change.
        model: tape.rows.length
        onMovementStarted: if (!tape.paused) tape.freeze(true)
        onMovementEnded: if (tape.reading && atYBeginning) tape.resume()
        delegate: Item {
            id: deal
            required property int index
            readonly property var entry: tape.rows[index] || null
            readonly property bool buy: !!entry && entry.side === "BUY"
            readonly property color ink: buy ? "#57e7b6" : "#ff8996"
            readonly property date stamp: new Date(entry ? entry.timestamp : 0)
            readonly property string direction: buy ? qsTr("Покупка") : qsTr("Продажа")
            width: prints.width
            height: tape.rowHeight
            visible: !!entry
            Accessible.role: Accessible.ListItem
            Accessible.name: direction + "  " + priceCell.text + "¢  " + qtyCell.text + "  " + timeCell.text
            HoverHandler { id: hover }
            ToolTip.visible: hover.hovered
            ToolTip.delay: 400
            ToolTip.text: direction + "  " + priceCell.text + "¢  ×  " + qtyCell.text + "\n"
                          + Qt.formatDateTime(stamp, "dd.MM.yyyy  HH:mm:ss.zzz")
            Rectangle {
                width: parent.width
                height: parent.height - 1
                color: deal.buy ? "#2312d699" : "#26ff5369"
            }
            Shape {
                x: tape.pad - 1
                y: Math.round((parent.height - 12) / 2)
                width: 12
                height: 12
                ShapePath {
                    strokeColor: "transparent"
                    fillColor: deal.ink
                    PathSvg { path: deal.buy ? "M0.7 9L6 2L11.3 9Z" : "M0.7 2.5L6 9.5L11.3 2.5Z" }
                }
            }
            component Cell: Text {
                height: deal.height - 1
                verticalAlignment: Text.AlignVCenter
                font.family: "Hack"
                font.pixelSize: tape.fontSize
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 9
                elide: Text.ElideRight
                color: "#f7f2f7"
            }
            Cell {
                id: priceCell
                x: tape.pad + (tape.slim ? 14 : 18)
                width: tape.slim ? 41 : 54
                font.weight: Font.Bold
                color: deal.ink
                text: deal.entry ? tape.price(deal.entry.price) + (tape.oneLine ? "¢" : "") : ""
            }
            Cell {
                id: qtyCell
                x: priceCell.x + priceCell.width + 3
                width: Math.max(0, tape.qtyEdge - x - 1)
                horizontalAlignment: Text.AlignRight
                text: deal.entry ? tape.quantity(deal.entry.size) : ""
            }
            Cell {
                id: timeCell
                x: tape.qtyEdge + 4
                width: Math.max(0, parent.width - x - tape.pad + 1)
                horizontalAlignment: Text.AlignRight
                text: Qt.formatTime(deal.stamp, "HH:mm:ss")
                color: "#decfd9"
                font.pixelSize: 12
            }
        }
    }
    Text {
        visible: !tape.collapsed && !prints.count
        anchors.centerIn: prints
        width: Math.max(0, prints.width - 14)
        height: Math.max(0, prints.height)
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        font.pixelSize: 12
        minimumPixelSize: 10
        fontSizeMode: Text.Fit
        wrapMode: Text.Wrap
        elide: Text.ElideRight
        color: "#cbbdca"
        text: tape.paused ? qsTr("Пауза") : tape.book.tapeLoading ? qsTr("Загружаем сделки…")
            : tape.offline ? qsTr("Ожидаем подключения к потоку сделок")
            : tape.book.tapeHistoryFailed ? qsTr("История недоступна. Ждём новых сделок…")
            : qsTr("Ждём сделок по этому исходу…")
    }
}
