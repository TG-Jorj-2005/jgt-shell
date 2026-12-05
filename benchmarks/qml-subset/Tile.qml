import QtQuick

Rectangle {
    id: tile
    property string label
    property bool active: false
    property bool focused: false
    property color foreground: focused ? "#101c30" : "#f5f7fb"
    readonly property real labelWidth: caption.implicitWidth
    readonly property color fill: focused ? "#a8caff" : active ? "#29313e" : "#202631"
    readonly property color tint: focused ? "#101c30" : "#f5f7fb"
    readonly property real overlay: mouse.pressed ? 0.08 : mouse.containsMouse ? 0.04 : 0
    signal clicked()

    width: 32
    height: 32
    radius: 6
    color: Qt.rgba(fill.r + (tint.r - fill.r) * overlay,
                   fill.g + (tint.g - fill.g) * overlay,
                   fill.b + (tint.b - fill.b) * overlay, 1)

    Text {
        id: caption
        anchors.centerIn: parent
        color: tile.foreground
        font.family: "sans-serif"
        font.pixelSize: 14
        font.weight: Font.DemiBold
        text: tile.label
        textFormat: Text.PlainText
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: tile.clicked()
    }
}
