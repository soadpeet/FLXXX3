import QtQuick

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PREPARATION: QUANTIZE as a small Q in the moving waveform, lit while it is on. A tap switches
// it. Another QUANTIZE BEAT VALUE than a whole beat (UTILITY) is written next to it.
Item {
    id: badge

    property bool on: false
    property string beat: ""
    property color accent: "#ff7a1a"
    // Height of the Q; the area for the finger is larger.
    property real size: 24
    property real touchMargin: size * 0.4
    signal toggled

    height: size
    width: Math.max(size, label.implicitWidth + size * 0.6)

    Rectangle {
        anchors.fill: parent
        border.color: badge.on ? badge.accent : "#8a8a96"
        border.width: Math.max(1, Math.round(badge.size * 0.06))
        color: badge.on ? badge.accent : Qt.rgba(0, 0, 0, 0.7)
        opacity: area.pressed ? 0.7 : 1
        radius: height / 2
    }
    Text {
        id: label

        anchors.centerIn: parent
        color: badge.on ? "#111111" : "#a6a6b0"
        font.pixelSize: Math.round(badge.size * 0.62)
        font.weight: Font.Bold
        text: badge.beat !== "" && badge.beat !== "1" ? "Q " + badge.beat : "Q"
    }
    MouseArea {
        id: area

        anchors.fill: parent
        anchors.margins: -badge.touchMargin
        onClicked: badge.toggled()
    }
}
