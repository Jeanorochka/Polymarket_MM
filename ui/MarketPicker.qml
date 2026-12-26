pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import "OutcomeStyle.js" as OutcomeStyle

Item {
    id: picker
    required property var session
    required property bool compact
    readonly property bool multiple: session.markets.length > 1
    implicitHeight: row.y + row.height

    Text {
        id: title
        visible: picker.multiple
        width: parent.width
        text: picker.session.title
        textFormat: Text.PlainText
        font.pixelSize: 13
        color: "#b7a7b3"
        elide: Text.ElideRight
    }
    Item {
        id: row
        width: parent.width
        y: picker.multiple ? title.implicitHeight + 7 : 0
        height: markets.height
        ComboBox {
            id: markets
            objectName: "markets"
            width: parent.width - group.width - 12
            height: Math.max(40, selectedText.implicitHeight + 12)
            model: picker.session.markets
            currentIndex: picker.session.marketIndex
            onActivated: index => picker.session.selectMarket(index)
            enabled: picker.multiple
            hoverEnabled: true
            leftPadding: picker.multiple ? 12 : 0
            rightPadding: picker.multiple ? 36 : 0
            verticalPadding: 6
            background: Rectangle {
                color: markets.hovered ? "#2d2731" : "#221e25"
                border.color: markets.visualFocus || markets.popup.visible ? "#c887a1" : "#3f3540"
                visible: picker.multiple
                radius: 8
            }
            contentItem: Text {
                id: selectedText
                text: markets.displayText
                textFormat: Text.PlainText
                color: "#f3ebf2"
                font.weight: Font.DemiBold
                font.pixelSize: picker.compact ? 14 : 16
                elide: Text.ElideRight
                wrapMode: Text.Wrap
                maximumLineCount: 2
                verticalAlignment: Text.AlignVCenter
            }
            indicator: Glyph {
                visible: picker.multiple
                x: markets.width - width - 10
                y: (markets.height - height) / 2
                name: "down"
            }
            delegate: ItemDelegate {
                id: option
                required property int index
                required property string modelData
                width: markets.popup.availableWidth
                highlighted: markets.highlightedIndex === index
                hoverEnabled: true
                padding: 11
                contentItem: Text {
                    text: option.modelData
                    textFormat: Text.PlainText
                    color: option.index === markets.currentIndex ? "#e2b2c7" : "#f2ebf1"
                    font.pixelSize: 14
                    wrapMode: Text.Wrap
                }
                background: Rectangle {
                    color: option.highlighted || option.hovered ? "#423242" : "transparent"
                    radius: 5
                }
            }
            popup: Popup {
                y: markets.height + 5
                width: markets.width
                implicitHeight: Math.min(contentItem.implicitHeight + 10, 290)
                padding: 5
                margins: 10
                contentItem: ListView {
                    clip: true
                    implicitHeight: contentHeight
                    model: markets.popup.visible ? markets.delegateModel : null
                    currentIndex: markets.highlightedIndex
                    highlightMoveDuration: 0
                    ScrollBar.vertical: ScrollBar { }
                }
                background: Rectangle { radius: 10; color: "#241f26"; border.color: "#4b3b4a" }
            }
        }
        Rectangle {
            id: group
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            height: 40
            width: Math.min(picker.width * 0.42, Math.max(picker.compact ? 122 : 154, choices.preferred))
            color: "#231e25"
            border.color: "#3d323d"
            radius: 9
            Row {
                id: choices
                readonly property real preferred: {
                    let biggest = 0
                    for (let i=0; i < buttons.count; ++i) {
                        const item = buttons.itemAt(i) as AbstractButton
                        if (item) biggest = Math.max(biggest, item.contentItem.implicitWidth)
                    }
                    return (biggest + 28) * buttons.count + 8
                }
                anchors.fill: parent
                anchors.margins: 4
                spacing: 3
                Repeater {
                    id: buttons
                    model: picker.session.outcomes
                    AbstractButton {
                        id: outcome
                        required property string modelData
                        required property int index
                        readonly property bool selected: index === picker.session.outcomeIndex
                        readonly property var scheme: OutcomeStyle.colors(modelData)
                        objectName: "outcome" + index
                        Accessible.role: Accessible.RadioButton
                        Accessible.checked: selected
                        width: (choices.width - (buttons.count - 1) * choices.spacing) / buttons.count
                        height: choices.height
                        text: modelData
                        hoverEnabled: true
                        onClicked: picker.session.selectOutcome(index)
                        contentItem: Text {
                            id: caption
                            text: outcome.text
                            textFormat: Text.PlainText
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                            color: outcome.scheme ? outcome.scheme.ink
                                : outcome.selected ? "#f9f2f7" : "#c5b5c3"
                        }
                        background: Rectangle {
                            color: outcome.selected ? (outcome.scheme ? outcome.scheme.fill : "#714659")
                                : outcome.hovered ? (outcome.scheme ? outcome.scheme.hover : "#382d37")
                                : "transparent"
                            radius: 6
                            border.color: outcome.visualFocus ? "#f7e9f2"
                                : outcome.selected ? (outcome.scheme ? outcome.scheme.edge : "#935e75")
                                : "transparent"
                        }
                    }
                }
            }
        }
    }
}
