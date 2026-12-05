import QtQuick

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode on the phone: the background like on the computer (PlayerBackdrop), without the
// graphical effects of Qt5Compat. The cover of the current track scaled up from a few pixels
// (that blurs it), darkened, with a soft orange glow at the top.
Rectangle {
    id: glow

    property var player: null
    readonly property url cover: player && player.current ? player.current.cover || "" : ""
    readonly property color accent: player ? player.accent : "#ff7a1a"

    color: "#000000"

    // The orange glow from the top.
    Rectangle {
        anchors.fill: parent
        opacity: coverImage.status === Image.Ready ? 0.35 : 1

        gradient: Gradient {
            GradientStop {
                color: Qt.rgba(glow.accent.r, glow.accent.g, glow.accent.b, 0.2)
                position: 0.0
            }
            GradientStop {
                color: Qt.rgba(glow.accent.r * 0.3, glow.accent.g * 0.15, glow.accent.b * 0.1, 0.1)
                position: 0.3
            }
            GradientStop {
                color: "transparent"
                position: 0.6
            }
        }
    }
    // A few pixels of the cover, scaled up smoothly: a blurred picture.
    Image {
        id: coverImage

        anchors.fill: parent
        asynchronous: true
        fillMode: Image.PreserveAspectCrop
        opacity: status === Image.Ready ? 0.45 : 0
        smooth: true
        source: glow.cover
        sourceSize: Qt.size(6, 6)

        Behavior on opacity {
            NumberAnimation {
                duration: 400
            }
        }
    }
    // Darker towards the bottom: the text stays easy to read.
    Rectangle {
        anchors.fill: parent

        gradient: Gradient {
            GradientStop {
                color: Qt.rgba(0, 0, 0, 0.3)
                position: 0.0
            }
            GradientStop {
                color: Qt.rgba(0, 0, 0, 0.75)
                position: 1.0
            }
        }
    }
}
