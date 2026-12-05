import QtQuick
import Qt5Compat.GraphicalEffects

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode on the computer: the background behind the slightly transparent panels. The
// cover of the current track, strongly blurred and darkened; without a cover a dark ground
// with a soft orange glow. Loaded only on the computer (Qt5Compat is not part of the phone
// build).
Rectangle {
    id: backdrop

    // The PlayerView (current track, accent colour).
    property var player: null
    readonly property url cover: player && player.current ? player.current.cover || "" : ""
    readonly property color accent: player ? player.accent : "#ff7a1a"

    color: "#000000"

    // The orange glow (also below a cover, faint).
    RadialGradient {
        anchors.fill: parent
        horizontalOffset: -parent.width * 0.28
        horizontalRadius: parent.width * 0.75
        opacity: coverImage.status === Image.Ready ? 0.25 : 1
        verticalOffset: -parent.height * 0.35
        verticalRadius: parent.height * 0.9

        gradient: Gradient {
            GradientStop {
                color: Qt.rgba(backdrop.accent.r, backdrop.accent.g, backdrop.accent.b, 0.22)
                position: 0.0
            }
            GradientStop {
                color: Qt.rgba(backdrop.accent.r * 0.25, backdrop.accent.g * 0.15, backdrop.accent.b * 0.1, 0.12)
                position: 0.45
            }
            GradientStop {
                color: "transparent"
                position: 1.0
            }
        }
    }
    Image {
        id: coverImage

        anchors.fill: parent
        asynchronous: true
        fillMode: Image.PreserveAspectCrop
        source: backdrop.cover
        sourceSize: Qt.size(256, 256)
        visible: false
    }
    FastBlur {
        anchors.fill: parent
        opacity: 0.55
        radius: 64
        source: coverImage
        visible: coverImage.status === Image.Ready

        Behavior on opacity {
            NumberAnimation {
                duration: 400
            }
        }
    }
    // Darker towards the bottom (the bar) and the edges: the text stays easy to read.
    Rectangle {
        anchors.fill: parent

        gradient: Gradient {
            GradientStop {
                color: Qt.rgba(0, 0, 0, 0.25)
                position: 0.0
            }
            GradientStop {
                color: Qt.rgba(0, 0, 0, 0.7)
                position: 1.0
            }
        }
    }
}
