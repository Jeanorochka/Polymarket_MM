pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

Rectangle {
    id: control
    required property var languagePrefs
    signal picked()
    implicitWidth: 250
    implicitHeight: 34
    radius: 8
    color: "#171419"
    border.color: "#40343e"
    Row {
        anchors.fill: parent
        anchors.margins: 3
        spacing: 4
        Repeater {
            model: ["ru", "en", "zh-CN"]
            AbstractButton {
                id: choice
                required property string modelData
                objectName: control.objectName + (modelData === "ru" ? "Ru" : modelData === "en" ? "En" : "Zh")
                width: (control.width - 14) / 3
                height: control.height - 6
                hoverEnabled: true
                readonly property bool chosen: control.languagePrefs.code === modelData
                text: modelData === "ru" ? "Русский" : modelData === "en" ? "English" : "简体中文"
                Accessible.role: Accessible.RadioButton
                Accessible.checked: chosen
                onClicked: {
                    control.languagePrefs.select(modelData)
                    control.picked()
                }
                contentItem: Text {
                    text: choice.text
                    color: choice.chosen ? "#fff3f8" : "#e4dbe2"
                    font.pixelSize: control.height > 40 ? 15 : 13
                    font.weight: Font.DemiBold
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 11
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 6
                    color: choice.chosen ? "#724456" : choice.hovered ? "#46313d" : "#271f28"
                    border.color: choice.visualFocus ? "#e4a4b9" : "transparent"
                }
            }
        }
    }
}
