import QtQuick
import QtQuick.Shapes

Item {
    id: icon
    required property string name
    property color ink: "#bbadba"
    implicitWidth: 18
    implicitHeight: 18
    // Paths use a shared 20 by 20 view box, including 2 px of optical padding.
    Shape {
        width: 20
        height: 20
        anchors.centerIn: parent
        scale: Math.min(icon.width, icon.height) / 20
        ShapePath {
            fillColor: "transparent"
            strokeColor: icon.ink
            strokeWidth: 1.65
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg {
                path: ({
                    detach: "M9 4H3V17H16V11 M12 2H18V8 M18 2L9 11",
                    dock: "M9 4H3V17H16V11 M8 6V12H14 M8 12L18 2",
                    eye: "M1.5 10Q4.7 4.5 10 4.5Q15.3 4.5 18.5 10Q15.3 15.5 10 15.5Q4.7 15.5 1.5 10Z M12.5 10A2.5 2.5 0 1 1 7.5 10A2.5 2.5 0 1 1 12.5 10Z",
                    eyeOff: "M2.5 2.5L17.5 17.5 M6 6Q3.4 7 1.5 10Q4.7 15.5 10 15.5Q12.2 15.5 14 14 M9 4.6Q14.8 3.9 18.5 10Q17.7 11.4 16.6 12.5 M8.2 8.2A2.5 2.5 0 0 0 11.8 11.8",
                    settings: "M8 2L8.7 1.5H11.4L12 3.6L13.5 4.3L15.5 3.5L17.3 5.4L16.3 7.3L17 8.6L19 9V11.4L17 12L16.3 13.2L17.1 15.1L15.3 16.9L13.4 16.2L12 16.8L11.5 18.6H8.5L8 16.8L6.6 16.2L4.7 16.9L2.9 15.1L3.7 13.2L3 12L1 11.4V9L3 8.6L3.7 7.3L2.7 5.4L4.5 3.5L6.5 4.3L8 3.6Z M13 10A3 3 0 1 1 7 10A3 3 0 1 1 13 10",
                    link: "M8.2 6.3L10.7 3.8A4 4 0 0 1 16.3 9.5L13.8 12 M11.8 13.7L9.3 16.2A4 4 0 0 1 3.7 10.5L6.2 8 M6.8 13.2L13.2 6.8",
                    paste: "M7 4H4V17.5H16V4H13 M7 2H13V6H7Z M7 10H13 M7 13.5H11",
                    close: "M5 5L15 15 M5 15L15 5",
                    open: "M3 10H17 M11 4L17 10L11 16",
                    down: "M5 7.5L10 12.5L15 7.5",
                    refresh: "M17 8A7.2 7.2 0 1 0 16.5 13.5 M17 3.5V8H12.5"
                })[icon.name] || ""
            }
        }
    }
}
