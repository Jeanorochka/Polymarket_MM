pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

Rectangle {
    id: root
    required property var labels
    required property int current
    signal picked(int index)
    implicitHeight: 34
    implicitWidth: 204
    color: "#161319"
    radius: 8
    border.color: "#3d343e"
    Row {
        anchors.fill: parent
        anchors.margins: 3
        spacing: 3
        Repeater {
            id: options
            model: root.labels
            AbstractButton {
                id: button
                required property int index
                required property string modelData
                readonly property bool chosen: index === root.current
                objectName: root.objectName + index
                Accessible.role: Accessible.RadioButton
                Accessible.checked: chosen
                text: modelData
                width: (parent.width - (options.count - 1) * 3) / options.count
                height: parent.height
                hoverEnabled: true
                onClicked: root.picked(index)
                background: Rectangle {
                    radius: 5
                    color: button.chosen ? "#523443" : button.hovered ? "#332832" : "transparent"
                    border.color: button.visualFocus ? "#f5bdd3" : button.chosen ? "#76495e" : "transparent"
                }
                contentItem: Text {
                    text: button.text
                    color: button.chosen ? "#ffe5f0" : "#c2b3bf"
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: 13
                    font.weight: Font.Medium
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 10
                }
            }
        }
    }
}
