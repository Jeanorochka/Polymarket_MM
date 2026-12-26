import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

Rectangle {
    id: panel
    required property bool loading
    required property string letter
    color: "#1b181e"
    radius: 14
    border.color: "#322b34"

    ColumnLayout {
        anchors.centerIn: parent
        spacing: 10
        Canvas {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: 252
            Layout.preferredHeight: 112
            Layout.bottomMargin: 13
            visible: !panel.loading && panel.height > 290
            onPaint: {
                const c = getContext("2d")
                c.clearRect(0, 0, width, height)
                c.lineWidth = 1
                c.strokeStyle = "#332b34"
                c.beginPath()
                for (let x = 14.5; x < width; x += 32) {
                    c.moveTo(x, 6)
                    c.lineTo(x, 104)
                }
                for (let y = 16.5; y < 110; y += 22) {
                    c.moveTo(6, y)
                    c.lineTo(width - 6, y)
                }
                c.stroke()
                function plot(points, stroke, fill) {
                    c.beginPath()
                    c.moveTo(points[0], points[1])
                    for (let i=2; i < points.length; i+=2) {
                        c.lineTo(points[i], points[i-1])
                        c.lineTo(points[i], points[i+1])
                    }
                    c.strokeStyle = stroke
                    c.lineWidth = 2.2
                    c.lineJoin = "round"
                    c.stroke()
                    c.lineTo(points[points.length-2],105)
                    c.lineTo(points[0],105)
                    const g = c.createLinearGradient(0, 18, 0, 105)
                    g.addColorStop(0, fill)
                    g.addColorStop(1, "transparent")
                    c.fillStyle = g
                    c.fill()
                }
                plot([8,17,28,30,40,37,61,59,86,68,95,84,112,89,120,99], "#42d5a5", "#4b20dcad")
                plot([132,99,140,80,155,73,170,57,195,46,203,24,226,14,244,14], "#ff7583", "#4bff7183")
            }
        }
        BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: panel.loading
            running: visible
            palette.dark: "#e2a7be"
        }
        Text {
            Layout.alignment: Qt.AlignHCenter
            text: panel.loading ? qsTr("Ищем рынок…") : qsTr("Стакан %1").arg(panel.letter)
            font.pixelSize: 20
            font.weight: Font.DemiBold
            color: "#f4ecf1"
        }
        Text {
            visible: !panel.loading
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Вставьте ссылку и выберите исход")
            color: "#bcaeb9"
            font.pixelSize: 13
        }
    }
}
