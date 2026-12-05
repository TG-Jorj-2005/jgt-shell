import QtQuick
import Quickshell

PopupWindow {
    id: calendar
    required property date today
    readonly property var weekdays: ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"]
    property date month: new Date(today.getFullYear(), today.getMonth(), 1)
    readonly property int firstDay: (month.getDay() + 6) % 7
    readonly property int lastDay: new Date(month.getFullYear(), month.getMonth() + 1, 0).getDate()

    function showCurrentMonth(): void {
        month = new Date(today.getFullYear(), today.getMonth(), 1);
        visible = true;
        panel.forceActiveFocus();
    }

    function changeMonth(delta: int): void {
        month = new Date(month.getFullYear(), month.getMonth() + delta, 1);
    }

    implicitWidth: 336
    implicitHeight: 284
    color: "transparent"
    grabFocus: true

    Rectangle {
        id: panel
        anchors.fill: parent
        color: "#202631"
        radius: 12
        border.color: "#8695ad"
        focus: true
        Keys.onEscapePressed: calendar.visible = false
        Keys.onLeftPressed: calendar.changeMonth(-1)
        Keys.onRightPressed: calendar.changeMonth(1)

        Text {
            id: heading
            anchors.top: parent.top
            anchors.topMargin: 8
            anchors.horizontalCenter: parent.horizontalCenter
            color: "#f5f7fb"
            text: calendar.month.toLocaleDateString(Qt.locale("en_US"), "MMMM yyyy")
            font.family: "sans-serif"
            font.pixelSize: 20
            font.weight: Font.DemiBold
        }

        Grid {
            anchors.top: heading.bottom
            anchors.topMargin: 4
            anchors.left: parent.left
            anchors.leftMargin: 8
            columns: 7
            spacing: 4

            Repeater {
                model: 49
                Rectangle {
                    required property int index
                    readonly property bool header: index < 7
                    readonly property int day: index - 6 - calendar.firstDay
                    readonly property bool highlighted: !header && day === calendar.today.getDate()
                        && calendar.month.getMonth() === calendar.today.getMonth()
                        && calendar.month.getFullYear() === calendar.today.getFullYear()

                    width: 42
                    height: 28
                    radius: 6
                    color: highlighted ? "#a8caff" : "transparent"

                    Text {
                        anchors.centerIn: parent
                        color: parent.highlighted ? "#101c30" : parent.header ? "#bec8d8" : "#f5f7fb"
                        text: parent.header ? calendar.weekdays[parent.index]
                              : parent.day > 0 && parent.day <= calendar.lastDay ? parent.day.toString() : ""
                        font.family: "sans-serif"
                        font.pixelSize: 12
                    }
                }
            }
        }
    }
}
