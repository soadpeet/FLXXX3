import QtQuick 2.12
import "Kit.js" as Kit
import "." as DJ

// A card with its parts below each other.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Rectangle {
    default property alias content: cardColumn.data

    color: Kit.card
    height: cardColumn.height + 32
    radius: 16
    width: parent ? parent.width : 0

    Column {
        id: cardColumn

        spacing: 12
        width: parent.width - 32
        x: 16
        y: 16
    }
}
