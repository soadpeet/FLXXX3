import QtQuick 2.12
import "Kit.js" as Kit
import "." as DJ

// A name with a switch; the whole row can be clicked.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Item {
    id: root

    property string text: ""
    property bool strong: false
    property bool checked: false
    signal clicked

    height: 26

    Text {
        anchors.verticalCenter: parent.verticalCenter
        color: Kit.text
        font.pixelSize: root.strong ? 15 : 14
        font.weight: root.strong ? Font.DemiBold : Font.Normal
        text: root.text
    }
    Rectangle {
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        color: root.checked ? Kit.accent : "#3a3a44"
        height: 24
        radius: 12
        width: 44

        Behavior on color {
            ColorAnimation {
                duration: 120
            }
        }

        Rectangle {
            color: "#ffffff"
            height: 18
            radius: 9
            width: 18
            x: root.checked ? 23 : 3
            y: 3

            Behavior on x {
                NumberAnimation {
                    duration: 120
                }
            }
        }
    }
    MouseArea {
        anchors.fill: parent
        anchors.margins: -4
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}
