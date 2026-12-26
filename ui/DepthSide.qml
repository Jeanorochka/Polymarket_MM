pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

AbstractButton {
    id: cell
    required property var level
    required property var ownLevels
    required property bool sell
    required property bool best
    required property int decimals
    required property real maxSize
    required property bool compact
    required property var book
    required property bool tradable
    signal choose(real cents)

    readonly property int inset: compact ? 9 : 15
    readonly property int gap: compact ? 5 : 8
    readonly property int digits: compact ? 12 : 14
    readonly property string priceLabel: level ? (level.price * 100).toFixed(decimals).replace(".", qsTr(",")) + "¢" : ""
    readonly property string sideName: sell ? qsTr("Продажа") : qsTr("Покупка")
    readonly property var own: level ? ownLevels[Math.round(level.price * 10000)] || null : null
    readonly property real ownSize: own ? own.units / 1e6 : 0
    readonly property int ownCount: own ? own.count : 0
    readonly property string ownDescription: ownCount === 0 ? ""
        : qsTr("Моих заявок на уровне — %1. Мой остаток — %2 шт.").arg(ownCount).arg(amount(ownSize, 6))
    property real pressedCents: 0
    property string pressedToken: ""
    hoverEnabled: true
    enabled: tradable && !!level
    focusPolicy: Qt.NoFocus
    Accessible.name: sideName + " " + priceLabel + "  " + quantity.text + "  " + ownDescription
    HoverHandler { cursorShape: cell.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

    // Freeze the suggestion at press time. Deeper rows select an explicit price.
    onPressed: {
        pressedCents = best ? book.suggestedCents(!sell) : Math.round(level.price * 10000) / 100
        pressedToken = book.tokenId
    }
    onClicked: {
        if (enabled && pressedToken && pressedToken === book.tokenId)
            choose(pressedCents)
    }

    function amount(n, digits = 2) {
        if (digits === 2 && n > 0 && n < 0.01) return qsTr("<0,01")
        const parts = Number(n).toFixed(digits).split(".")
        const whole = parts[0].replace(/\B(?=(\d{3})+(?!\d))/g, " ")
        const fraction = (parts[1] || "").replace(/0+$/, "")
        return whole + (fraction ? qsTr(",") + fraction : "")
    }

    background: Item {
        Rectangle {
            anchors.fill: parent
            visible: cell.ownCount > 0
            color: "#40351f"
        }
        Rectangle {
            height: Math.max(0, parent.height - 1)
            width: cell.level && cell.maxSize > 0
                ? Math.max(1, Math.round(parent.width * Math.min(1, cell.level.size / cell.maxSize))) : 0
            x: cell.sell ? 0 : parent.width - width
            color: cell.ownCount ? "#76551c" : cell.sell ? "#663d49" : "#1d5e51"
        }
        Rectangle {
            anchors.fill: parent
            color: cell.down ? "#25ffffff" : cell.hovered ? "#12ffffff" : "transparent"
            border.width: cell.ownCount ? 1 : 0
            border.color: "#e5b254"
        }
    }

    component NumberLabel: Text {
        height: parent.height
        verticalAlignment: Text.AlignVCenter
        horizontalAlignment: cell.sell ? Text.AlignRight : Text.AlignLeft
        color: cell.ownCount ? "#ffe5a0" : cell.best ? "#ffffff" : "#ede8ed"
        font.family: "Hack"
        font.weight: cell.best || cell.ownCount ? Font.Bold : Font.Normal
        font.pixelSize: cell.digits
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 9
        textFormat: Text.PlainText
    }
    contentItem: Item {
        NumberLabel {
            id: price
            x: cell.sell ? parent.width - width - cell.inset : cell.inset
            width: Math.min(83, parent.width * 0.39)
            text: cell.priceLabel.slice(0, -1)
        }
        NumberLabel {
            id: quantity
            x: cell.sell ? cell.gap : price.x + price.width + 3
            width: parent.width - price.width - cell.inset - cell.gap - 3
            horizontalAlignment: cell.sell ? Text.AlignLeft : Text.AlignRight
            text: cell.level ? cell.amount(cell.level.size) : ""
        }
    }
}
