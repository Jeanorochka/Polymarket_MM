pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

Popup {
    id: root
    required property Item dragHandle
    property string gripName: "ticketGrip"
    readonly property bool gripHovered: grip.containsMouse

    parent: Overlay.overlay
    // Keep the requested position between openings. Clamp the displayed
    // position independently as the overlay and each page change size.
    property point pinned: Qt.point(-1, -1)
    function bounded(value, space) {
        return Math.max(6, Math.min(value, space - 6))
    }
    x: pinned.x < 0 ? Math.round((parent.width - width) / 2) : bounded(pinned.x, parent.width - width)
    y: pinned.y < 0 ? Math.round((parent.height - height) / 2) : bounded(pinned.y, parent.height - height)

    readonly property MouseArea grip: MouseArea {
        parent: root.dragHandle
        anchors.fill: parent
        objectName: root.gripName
        hoverEnabled: true
        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
        property point offset
        onPressed: mouse => {
            const p = mapToItem(root.parent, mouse.x, mouse.y)
            offset = Qt.point(p.x - root.x, p.y - root.y)
        }
        onPositionChanged: mouse => {
            if (!pressed) return
            const p = mapToItem(root.parent, mouse.x, mouse.y)
            root.pinned = Qt.point(root.bounded(p.x - offset.x, root.parent.width - root.width),
                                   root.bounded(p.y - offset.y, root.parent.height - root.height))
        }
        onDoubleClicked: root.pinned = Qt.point(-1, -1)
    }
}
