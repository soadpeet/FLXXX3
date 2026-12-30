import QtQuick 2.12
import "Kit.js" as Kit
import "." as DJ

// The round tick of a row. on: chosen; done: nothing to do any more; possible: can be chosen.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Rectangle {
    id: root

    property bool on: false
    property bool possible: true
    property bool done: false

    border.color: on ? Kit.accent : "#5a5a66"
    border.width: possible ? 2 : 0
    color: on ? Kit.accent : "transparent"
    height: 22
    radius: 11
    width: 22

    DJ.PlayerIcon {
        anchors.centerIn: parent
        color: root.on ? "#141414" : Kit.good
        height: root.on ? 13 : 17
        lineWidth: 2.2
        name: "check"
        visible: root.on || root.done
        width: height
    }
}
