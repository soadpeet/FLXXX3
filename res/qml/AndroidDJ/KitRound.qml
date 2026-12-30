import QtQuick 2.12
import "Kit.js" as Kit
import "." as DJ

// A round button with an icon only.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Rectangle {
    id: root

    property string icon: "close"
    signal clicked

    color: roundTap.pressed ? Qt.rgba(1, 1, 1, 0.2) : roundTap.containsMouse ? Qt.rgba(1, 1, 1, 0.14) : Kit.soft
    height: 36
    opacity: enabled ? 1 : 0.35
    radius: height / 2
    width: height

    DJ.PlayerIcon {
        anchors.centerIn: parent
        color: Kit.text
        height: 16
        name: root.icon
        visible: root.icon !== "minus"
        width: 16
    }
    // (The minus of PlayerIcon has a circle of its own.)
    Rectangle {
        anchors.centerIn: parent
        color: Kit.text
        height: 1.5
        visible: root.icon === "minus"
        width: 11
    }
    MouseArea {
        id: roundTap

        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        hoverEnabled: true
        onClicked: root.clicked()
    }
}
