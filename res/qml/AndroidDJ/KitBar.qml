import QtQuick 2.12
import "Kit.js" as Kit
import "." as DJ

// A thin bar: value from 0 to 1, or running to and fro (endless) when nobody knows how long.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Rectangle {
    id: root

    property real value: 0
    property bool endless: false
    property color tone: Kit.accent

    clip: true
    color: Kit.soft
    height: 6
    radius: 3

    Rectangle {
        color: root.tone
        height: parent.height
        radius: 3
        visible: !root.endless
        width: parent.width * Math.max(0, Math.min(1, root.value))

        Behavior on width {
            NumberAnimation {
                duration: 150
            }
        }
    }
    Rectangle {
        id: runner

        color: root.tone
        height: parent.height
        radius: 3
        visible: root.endless
        width: parent.width * 0.3

        SequentialAnimation on x {
            loops: Animation.Infinite
            running: root.endless && root.visible

            NumberAnimation {
                duration: 1100
                easing.type: Easing.InOutQuad
                from: -runner.width
                to: root.width
            }
        }
    }
}
