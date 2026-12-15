import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PREPARATION on the phone: puts the track of a deck into a playlist. Slides in over the buttons
// (the waveforms stay free): the favourite playlists, a tap puts the track in or takes it out,
// "All playlists" for the rest.
Popup {
    id: sheet

    required property var prep
    readonly property var player: prep.player
    readonly property real u: player.u
    readonly property real f: player.f
    property string trackId: ""
    property string trackTitle: ""
    readonly property var inLists: {
        player.listRevision;
        return sheet.opened && trackId !== "" ? Mixxx.PcSync.playlistsOfTrack(trackId) : [];
    }

    function openFor(id, title) {
        sheet.trackId = id;
        sheet.trackTitle = title;
        sheet.open();
    }

    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    dim: false
    focus: true
    height: Math.min(Math.round(prep.height * 0.46), sheetHead.height + chips.implicitHeight + sheetFoot.height + topPadding + bottomPadding + Math.round(u * 1.4))
    modal: true
    padding: Math.round(u * 0.9)
    bottomPadding: Math.round(u * 0.9) + prep.bottomInset
    width: prep.width
    x: 0
    y: prep.height - height

    background: Rectangle {
        color: "#1c1c22"

        Rectangle {
            color: sheet.player.accent
            height: 2
            width: parent.width
        }
    }

    contentItem: Item {
        Column {
            id: sheetHead

            width: parent.width

            Text {
                color: "#8a8a96"
                font.letterSpacing: 1
                font.pixelSize: Math.round(sheet.f * 0.62)
                text: "ADD TO PLAYLIST"
            }
            Text {
                color: "#ffffff"
                elide: Text.ElideRight
                font.pixelSize: Math.round(sheet.f * 0.95)
                font.weight: Font.DemiBold
                text: sheet.trackTitle
                width: parent.width
            }
        }
        Flickable {
            anchors.bottom: sheetFoot.top
            anchors.bottomMargin: Math.round(sheet.u * 0.7)
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: sheetHead.bottom
            anchors.topMargin: Math.round(sheet.u * 0.7)
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            contentHeight: chips.implicitHeight
            interactive: contentHeight > height

            Flow {
                id: chips

                spacing: Math.round(sheet.u * 0.5)
                width: parent.width

                Text {
                    color: "#a6a6b0"
                    font.pixelSize: Math.round(sheet.f * 0.75)
                    text: "Playlists marked with a star (All playlists) are shown here."
                    visible: sheet.player.favEntries.length === 0
                    width: chips.width
                    wrapMode: Text.Wrap
                }
                Repeater {
                    model: sheet.player.favEntries

                    Rectangle {
                        id: chip

                        required property var modelData
                        readonly property bool inside: sheet.inLists.indexOf(modelData.id) >= 0

                        border.color: inside ? sheet.player.accent : "#3a3a44"
                        border.width: 1
                        color: inside ? Qt.rgba(sheet.player.accent.r, sheet.player.accent.g, sheet.player.accent.b, 0.28) : (chipArea.pressed ? "#3a3a46" : "#26262d")
                        height: Math.round(sheet.u * 2.7)
                        radius: height / 2
                        width: Math.min(chips.width, chipText.implicitWidth + Math.round(sheet.u * 2))

                        Text {
                            id: chipText

                            anchors.centerIn: parent
                            color: chip.inside ? "#ffffff" : "#d4d4dc"
                            elide: Text.ElideRight
                            font.pixelSize: Math.round(sheet.f * 0.85)
                            font.weight: chip.inside ? Font.DemiBold : Font.Normal
                            text: (chip.inside ? "\u2713 " : "+ ") + chip.modelData.name
                            width: Math.min(implicitWidth, chips.width - Math.round(sheet.u * 2))
                        }
                        MouseArea {
                            id: chipArea

                            anchors.fill: parent
                            onClicked: {
                                if (chip.inside)
                                    Mixxx.PcSync.removeFromPlaylist(chip.modelData.id, sheet.trackId);
                                else if (Mixxx.PcSync.addToPlaylist(chip.modelData.id, sheet.trackId))
                                    sheet.player.rememberPlaylist(chip.modelData.id);
                            }
                        }
                    }
                }
            }
        }
        Item {
            id: sheetFoot

            anchors.bottom: parent.bottom
            height: Math.round(sheet.u * 2.4)
            width: parent.width

            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: sheet.player.accent
                font.pixelSize: Math.round(sheet.f * 0.85)
                font.weight: Font.DemiBold
                text: "All playlists \u2026"

                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -Math.round(sheet.u * 0.7)
                    onClicked: {
                        sheet.close();
                        sheet.player.openPlaylistPicker(sheet.trackId, sheet.trackTitle);
                    }
                }
            }
            Text {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                color: "#d4d4dc"
                font.pixelSize: Math.round(sheet.f * 0.85)
                font.weight: Font.DemiBold
                text: "Done"

                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -Math.round(sheet.u * 0.7)
                    onClicked: sheet.close()
                }
            }
        }
    }
}
