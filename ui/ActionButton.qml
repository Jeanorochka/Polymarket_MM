import QtQuick
import QtQuick.Controls

AbstractButton {
    id: control
    property string glyph: ""
    property bool primary: false
    property string hint: ""
    property color ink: primary ? "white" : hovered ? "#fdf8fc" : "#c4b6c4"
    implicitHeight: 34
    implicitWidth: Math.max(implicitHeight, content.implicitWidth + (text ? 28 : 12))
    hoverEnabled: true
    opacity: enabled ? 1 : 0.45
    Accessible.name: text || hint
    ToolTip.text: hint
    ToolTip.visible: hovered && !!hint
    ToolTip.delay: 500
    background: Rectangle {
        radius: 8
        color: control.primary ? (control.down ? "#713f55" : control.hovered ? "#9e5a76" : "#8a4c65")
                               : (control.down ? "#403543" : control.hovered ? "#352b35" : "transparent")
        border.color: control.visualFocus ? "#e7c6d6" : "transparent"
    }
    contentItem: Item {
        implicitWidth: content.implicitWidth
        implicitHeight: content.implicitHeight
        Row {
            id: content
            anchors.centerIn: parent
            spacing: 8
            Glyph {
                anchors.verticalCenter: parent.verticalCenter
                visible: !!control.glyph && control.glyph !== "open"
                name: control.glyph
                ink: control.ink
            }
            Text {
                visible: !!control.text
                text: control.text
                anchors.verticalCenter: parent.verticalCenter
                font.pixelSize: 14
                font.weight: Font.DemiBold
                color: control.ink
            }
            Glyph {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.glyph === "open"
                name: "open"
                ink: control.ink
            }
        }
    }
}
