import QtQuick

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PREPARATION on the phone: the small + of a deck. A tap opens the playlists (PlaylistSheet), a
// long press puts the track into the playlist used last.
Item {
    id: button

    required property var prep
    required property string group
    readonly property string trackId: prep.playlistIdOf(group)
    property real touchMargin: height * 0.3

    visible: trackId !== ""
    width: height

    Rectangle {
        anchors.fill: parent
        border.color: button.prep.player.accent
        border.width: Math.max(1, Math.round(height * 0.05))
        color: area.pressed ? button.prep.player.accent : "#26262d"
        radius: height / 2
    }
    Repeater {
        model: 2

        Rectangle {
            required property int index

            anchors.centerIn: parent
            color: area.pressed ? "#111111" : button.prep.player.accent
            height: index === 0 ? Math.max(2, Math.round(button.height * 0.09)) : Math.round(button.height * 0.48)
            width: index === 0 ? Math.round(button.height * 0.48) : Math.max(2, Math.round(button.height * 0.09))
        }
    }
    MouseArea {
        id: area

        anchors.fill: parent
        anchors.margins: -button.touchMargin
        onClicked: button.prep.openPlaylists(button.group)
        onPressAndHold: button.prep.addToLastPlaylist(button.group)
    }
}
