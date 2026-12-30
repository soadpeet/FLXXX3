import QtQuick 2.12
import "Kit.js" as Kit
import "." as DJ

// One of several, next to each other: [{ key, text, off }].
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Rectangle {
    id: root

    property var options: []
    property string value: ""
    signal picked(string key)

    color: Qt.rgba(0, 0, 0, 0.35)
    height: 40
    radius: 12

    Row {
        anchors.fill: parent
        anchors.margins: 4

        Repeater {
            model: root.options

            Rectangle {
                required property var modelData
                readonly property bool on: modelData.key === root.value

                color: on ? Kit.tint(Kit.accent, 0.22) : choiceTap.containsMouse && !modelData.off ? Kit.soft : "transparent"
                height: parent.height
                opacity: modelData.off ? 0.35 : 1
                radius: 9
                width: parent.width / root.options.length

                Behavior on color {
                    ColorAnimation {
                        duration: 110
                    }
                }

                Text {
                    anchors.centerIn: parent
                    color: parent.on ? Kit.accent : Kit.text
                    font.pixelSize: 13
                    font.weight: parent.on ? Font.DemiBold : Font.Normal
                    text: parent.modelData.text
                }
                MouseArea {
                    id: choiceTap

                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    enabled: !parent.modelData.off
                    hoverEnabled: true
                    onClicked: root.picked(parent.modelData.key)
                }
            }
        }
    }
}
