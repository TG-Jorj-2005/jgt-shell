import QtQuick
import Quickshell
import Quickshell.Wayland

ShellRoot {
    id: shell
    property bool announced: false
    property date now: new Date()
    readonly property string clockText: Qt.formatDateTime(now, "HH:mm")

    function updateClock(): void {
        now = new Date();
        minute.interval = 60000 - (now.getTime() % 60000);
        minute.start();
    }

    function announceReady(): void {
        if (!announced) {
            announced = true;
            console.log("JGT-QML-READY");
        }
    }

    Component.onCompleted: updateClock()
    Timer {
        id: minute
        onTriggered: shell.updateClock()
    }

    NiriState { id: niri }

    Variants {
        model: Quickshell.screens
        delegate: Component {
            Scope {
                id: output
                required property ShellScreen modelData

                PanelWindow {
                    screen: output.modelData
                    anchors { top: true; bottom: true; left: true; right: true }
                    WlrLayershell.layer: WlrLayer.Background
                    WlrLayershell.namespace: "jgt-qml-wallpaper"
                    exclusionMode: ExclusionMode.Ignore
                    color: "#080808"
                }

                PanelWindow {
                    id: bar
                    screen: output.modelData
                    anchors { top: true; left: true; right: true }
                    WlrLayershell.layer: WlrLayer.Top
                    WlrLayershell.namespace: "jgt-qml-bar"
                    implicitHeight: 40
                    exclusiveZone: 40
                    color: "transparent"

                    Rectangle {
                        id: barPanel
                        readonly property var nativeWindow: Window.window
                        anchors.fill: parent
                        color: "#202631"
                        radius: 12
                        border.color: "#8695ad"
                        clip: true

                        Connections {
                            target: barPanel.nativeWindow
                            enabled: !shell.announced
                            function onFrameSwapped() {
                                if (bar.visible)
                                    shell.announceReady();
                            }
                        }

                        Flickable {
                            id: strip
                            anchors.left: parent.left
                            anchors.leftMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(pills.width, Math.max(0, clock.x - 24))
                            height: 32
                            contentWidth: pills.width
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds

                            Row {
                                id: pills
                                spacing: 4
                                Repeater {
                                    model: niri.workspacePills(output.modelData.name)
                                    Tile {
                                        required property var modelData
                                        radius: 16
                                        active: modelData.active
                                        focused: modelData.focused
                                        foreground: focused ? "#101c30" : active ? "#f5f7fb" : "#bec8d8"
                                        label: modelData.index.toString()
                                        onClicked: niri.sendAction({FocusWorkspace: {reference: {Id: modelData.id}}})
                                    }
                                }
                            }
                        }

                        Text {
                            anchors.left: strip.right
                            anchors.right: clock.left
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            horizontalAlignment: Text.AlignHCenter
                            color: "#bec8d8"
                            text: niri.available ? niri.focusedApp : "Compositor unavailable"
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            font.family: "sans-serif"
                            font.pixelSize: 14
                        }

                        Tile {
                            id: clock
                            anchors.right: parent.right
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.ceil(labelWidth) + 16
                            label: shell.clockText
                            onClicked: calendar.visible ? calendar.visible = false : calendar.showCurrentMonth()
                        }
                    }

                    Calendar {
                        id: calendar
                        anchor.item: clock
                        anchor.edges: Edges.Bottom | Edges.Right
                        anchor.gravity: Edges.Bottom | Edges.Left
                        today: shell.now
                        visible: false
                    }
                }

                PanelWindow {
                    screen: output.modelData
                    anchors { bottom: true; left: true; right: true }
                    WlrLayershell.layer: WlrLayer.Top
                    WlrLayershell.namespace: "jgt-qml-dock"
                    implicitHeight: 40
                    exclusiveZone: 0
                    color: "transparent"

                    Rectangle {
                        anchors.fill: parent
                        color: "#202631"
                        radius: 12
                        border.color: "#8695ad"
                        clip: true

                        Flickable {
                            anchors.centerIn: parent
                            width: Math.min(parent.width - 8, tiles.width)
                            height: 32
                            contentWidth: tiles.width
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds

                            Row {
                                id: tiles
                                spacing: 4
                                Repeater {
                                    model: niri.apps
                                    Tile {
                                        required property var modelData
                                        active: true
                                        focused: modelData.focused
                                        label: {
                                            const last = modelData.appId.split(".").pop() || modelData.appId;
                                            const first = Array.from(last)[0];
                                            return /^[a-z]$/.test(first) ? first.toUpperCase() : first;
                                        }
                                        onClicked: niri.sendAction({FocusWindow: {id: modelData.id}})
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
