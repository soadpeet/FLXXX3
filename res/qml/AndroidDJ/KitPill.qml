import QtQuick 2.12
import "Kit.js" as Kit
import "." as DJ

// A round button with a text (and an icon). main: the one that does it.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Rectangle {
    id: root

    property string text: ""
    property string icon: ""
    property bool main: false
    property bool active: false
    // Takes something away: red.
    property bool danger: false
    property color textColor: main && !enabled ? Kit.dim : danger ? Kit.bad : main ? "#141414" : active ? Kit.accent : Kit.text
    property int size: 13
    signal clicked

    color: main && enabled ? (pillTap.pressed ? "#d46515" : pillTap.containsMouse ? "#ff8f3d" : Kit.accent)
        : danger ? Kit.tint(Kit.bad, pillTap.containsMouse ? 0.28 : 0.16) : active ? Kit.tint(Kit.accent, 0.18) : pillTap.pressed ? Qt.rgba(1, 1, 1, 0.18) : pillTap.containsMouse ? Qt.rgba(1, 1, 1, 0.12) : Kit.soft
    height: 32
    opacity: enabled || main ? 1 : 0.35
    radius: height / 2
    width: pillRow.width + 28

    Behavior on color {
        ColorAnimation {
            duration: 110
        }
    }

    Row {
        id: pillRow

        anchors.centerIn: parent
        spacing: 7

        DJ.PlayerIcon {
            anchors.verticalCenter: parent.verticalCenter
            color: root.textColor
            height: 14
            name: root.icon !== "" ? root.icon : "plus"
            visible: root.icon !== ""
            width: 14
        }
        Text {
            color: root.textColor
            font.pixelSize: root.size
            font.weight: root.main || root.active ? Font.DemiBold : Font.Normal
            text: root.text
        }
    }
    MouseArea {
        id: pillTap

        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        hoverEnabled: true
        onClicked: root.clicked()
    }
}
