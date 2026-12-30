import QtQuick 2.12
import QtQuick.Controls 2.12
import "Kit.js" as Kit
import "." as DJ

// The thin scroll bar of a list.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
ScrollBar {
    id: root

    policy: size < 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
    width: 10

    background: Item {}
    contentItem: Rectangle {
        color: root.pressed ? "#66ffffff" : root.hovered ? "#4dffffff" : "#2effffff"
        radius: 3
    }
}
