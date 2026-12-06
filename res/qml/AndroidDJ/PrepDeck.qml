import Mixxx 1.0 as Mixxx
import QtQuick
import "../" as Skin
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PREPARATION mode: one deck (deck 1) above the library to prepare tracks: the moving
// waveform, the whole track (a click jumps there), CUE / PLAY, beat jumps, hot cues 1-8 and
// the beat grid. A click on a track in the list loads it here (it does not start).
//
// With a DJ mixer: deck 1 of the mixer works on this deck as well (jog wheel, pads, PLAY,
// CUE), and the sound goes through channel 1 of the mixer. Without one: mouse and keyboard
// (SPACE play / pause, 1-8 hot cues, LEFT / RIGHT beat jump).
Item {
    id: deck

    required property var player
    // Waveform sketch of the whole track (from the player).
    property var levels: []
    readonly property string group: "[Channel1]"
    readonly property real u: player.u
    readonly property real f: player.f
    readonly property var track: deckPlayer ? deckPlayer.currentTrack : null
    readonly property var deckPlayer: Mixxx.PlayerManager.getPlayer(group)
    readonly property bool loaded: trackLoaded.value > 0
    // Keys work while nothing else (a menu, a dialog) is open.
    property bool keysEnabled: true

    function timeText(s) {
        if (!(s >= 0))
            return "-:--";
        const m = Math.floor(s / 60);
        const sec = Math.floor(s % 60);
        return m + ":" + (sec < 10 ? "0" : "") + sec;
    }
    // A button of the mixer: pressed while held.
    function tap(proxy) {
        proxy.value = 1;
        proxy.value = 0;
    }

    Mixxx.ControlProxy { id: trackLoaded; group: deck.group; key: "track_loaded" }
    Mixxx.ControlProxy { id: playControl; group: deck.group; key: "play" }
    Mixxx.ControlProxy { id: cueControl; group: deck.group; key: "cue_default" }
    Mixxx.ControlProxy { id: positionControl; group: deck.group; key: "playposition" }
    Mixxx.ControlProxy { id: durationControl; group: deck.group; key: "duration" }
    Mixxx.ControlProxy { id: bpmControl; group: deck.group; key: "bpm" }
    Mixxx.ControlProxy { id: jumpBack; group: deck.group; key: "beatjump_backward" }
    Mixxx.ControlProxy { id: jumpForward; group: deck.group; key: "beatjump_forward" }
    Mixxx.ControlProxy { id: jumpSize; group: deck.group; key: "beatjump_size" }
    Mixxx.ControlProxy { id: gridEarlier; group: deck.group; key: "beats_translate_earlier" }
    Mixxx.ControlProxy { id: gridLater; group: deck.group; key: "beats_translate_later" }
    Mixxx.ControlProxy { id: gridHere; group: deck.group; key: "beats_translate_curpos" }
    Mixxx.ControlProxy { id: bpmHalve; group: deck.group; key: "beats_set_halve" }
    Mixxx.ControlProxy { id: bpmDouble; group: deck.group; key: "beats_set_double" }
    Mixxx.ControlProxy { id: gridUndo; group: deck.group; key: "beats_undo_adjustment" }

    implicitHeight: buttonRow.y + buttonRow.height + Math.round(u * 0.7)
    readonly property real elapsed: durationControl.value * positionControl.value

    Rectangle {
        anchors.fill: parent
        color: "#0c0c10"
    }
    Rectangle {
        anchors.bottom: parent.bottom
        color: Qt.rgba(1, 1, 1, 0.08)
        height: 1
        width: parent.width
    }

    // ---- title line ----
    Item {
        id: titleLine

        height: Math.round(deck.u * 2.4)

        anchors {
            left: parent.left
            leftMargin: Math.round(deck.u * 0.8)
            right: parent.right
            rightMargin: Math.round(deck.u * 0.8)
            top: parent.top
        }

        Text {
            anchors.left: parent.left
            anchors.right: infoText.left
            anchors.rightMargin: deck.u
            anchors.verticalCenter: parent.verticalCenter
            color: deck.loaded ? "#ffffff" : "#8a8a96"
            elide: Text.ElideRight
            font.pixelSize: Math.round(deck.f * 0.9)
            font.weight: Font.DemiBold
            text: deck.loaded && deck.track ? (deck.track.title || "?") + (deck.track.artist ? "   ·   " + deck.track.artist : "")
                                            : "PREPARATION  ·  click a track to load it"
        }
        Text {
            id: infoText

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            color: "#c8c8d0"
            font.family: "monospace"
            font.pixelSize: Math.round(deck.f * 0.8)
            text: deck.loaded ? bpmControl.value.toFixed(2) + " BPM   " + (deck.player.current ? deck.player.keyTextOf(deck.player.current) : (deck.track ? deck.track.keyText : "")) + "   "
                                + deck.timeText(deck.elapsed) + " / -" + deck.timeText(durationControl.value - deck.elapsed) : ""
        }
    }

    // ---- moving waveform ----
    Rectangle {
        id: waveBox

        clip: true
        color: "#060608"
        height: Math.round(deck.u * 6.5)

        anchors {
            left: parent.left
            right: parent.right
            top: titleLine.bottom
        }

        Skin.WaveformDisplay {
            anchors.fill: parent
            group: deck.group
            visible: deck.loaded
        }
    }

    // ---- the whole track: a click jumps there ----
    DJ.PlayerWaveform {
        id: overview

        active: deck.loaded
        height: Math.round(deck.u * 1.6)
        levels: deck.loaded ? deck.levels : []
        player: deck.player
        position: positionControl.value
        restColor: "#4a4a54"

        anchors {
            left: parent.left
            leftMargin: Math.round(deck.u * 0.8)
            right: parent.right
            rightMargin: Math.round(deck.u * 0.8)
            top: waveBox.bottom
            topMargin: Math.round(deck.u * 0.3)
        }

        onSeek: position => positionControl.value = position
    }

    // ---- buttons ----
    component DeckButton: Rectangle {
        id: button

        property string text: ""
        property string tip: ""
        property bool lit: false
        property color litColor: deck.player.accent
        signal pressed
        signal released
        signal rightClicked

        border.color: lit ? litColor : "#3a3a44"
        border.width: 1
        color: buttonArea.pressed ? "#2e2e38" : (lit ? Qt.rgba(litColor.r, litColor.g, litColor.b, 0.22) : (buttonArea.containsMouse ? "#22222a" : "#16161b"))
        height: Math.round(deck.u * 2.2)
        opacity: deck.loaded ? 1 : 0.4
        radius: Math.round(deck.u * 0.3)
        width: Math.max(Math.round(deck.u * 2.6), buttonText.implicitWidth + Math.round(deck.u * 1.2))

        Text {
            id: buttonText

            anchors.centerIn: parent
            color: button.lit ? "#ffffff" : "#d4d4dc"
            font.pixelSize: Math.round(deck.f * 0.68)
            font.weight: Font.DemiBold
            text: button.text
        }
        MouseArea {
            id: buttonArea

            acceptedButtons: Qt.LeftButton | Qt.RightButton
            anchors.fill: parent
            enabled: deck.loaded
            hoverEnabled: true
            onPressed: mouse => {
                if (mouse.button === Qt.LeftButton)
                    button.pressed();
            }
            onReleased: mouse => {
                if (mouse.button === Qt.LeftButton)
                    button.released();
                else
                    button.rightClicked();
            }
        }
    }
    component Group: Text {
        color: "#6e6e78"
        font.letterSpacing: 1
        font.pixelSize: Math.round(deck.f * 0.5)
    }

    // A narrow window: the groups go on below each other.
    Flow {
        id: buttonRow

        spacing: Math.round(deck.u * 1.4)

        anchors {
            left: parent.left
            leftMargin: Math.round(deck.u * 0.8)
            right: parent.right
            rightMargin: Math.round(deck.u * 0.8)
            top: overview.bottom
            topMargin: Math.round(deck.u * 0.5)
        }

        Column {
            spacing: Math.round(deck.u * 0.2)

            Group {
                text: "TRANSPORT"
            }
            Row {
                spacing: Math.round(deck.u * 0.3)

                DeckButton {
                    text: "CUE"
                    onPressed: cueControl.value = 1
                    onReleased: cueControl.value = 0
                }
                DeckButton {
                    lit: playControl.value > 0
                    litColor: "#3ddc84"
                    text: playControl.value > 0 ? "PAUSE" : "PLAY"
                    onPressed: playControl.value = playControl.value > 0 ? 0 : 1
                }
                DeckButton {
                    text: "◀ " + jumpSize.value
                    onPressed: deck.tap(jumpBack)
                }
                DeckButton {
                    text: jumpSize.value + " ▶"
                    onPressed: deck.tap(jumpForward)
                }
            }
        }
        Column {
            spacing: Math.round(deck.u * 0.2)

            Group {
                text: "HOT CUES  (click: set / jump, right click: delete)"
            }
            Row {
                spacing: Math.round(deck.u * 0.25)

                Repeater {
                    model: 8

                    DeckButton {
                        id: pad

                        required property int index

                        lit: cue.isSet
                        litColor: cue.color
                        text: String.fromCharCode(65 + index)
                        width: Math.round(deck.u * 2.4)
                        onPressed: cue.activate = 1
                        onReleased: cue.activate = 0
                        onRightClicked: {
                            cue.clear = 1;
                            cue.clear = 0;
                        }

                        Skin.Hotcue {
                            id: cue

                            group: deck.group
                            hotcueNumber: pad.index + 1
                        }
                    }
                }
            }
        }
        Column {
            spacing: Math.round(deck.u * 0.2)

            Group {
                text: "BEAT GRID"
            }
            Row {
                spacing: Math.round(deck.u * 0.3)

                DeckButton {
                    text: "◀ GRID"
                    onPressed: deck.tap(gridEarlier)
                }
                DeckButton {
                    text: "GRID ▶"
                    onPressed: deck.tap(gridLater)
                }
                DeckButton {
                    text: "1 HERE"
                    onPressed: deck.tap(gridHere)
                }
                DeckButton {
                    text: "BPM ½"
                    onPressed: deck.tap(bpmHalve)
                }
                DeckButton {
                    text: "BPM ×2"
                    onPressed: deck.tap(bpmDouble)
                }
                DeckButton {
                    text: "UNDO"
                    onPressed: deck.tap(gridUndo)
                }
            }
        }
    }

    // ---- keyboard (also without a DJ mixer) ----
    Shortcut {
        enabled: deck.visible && deck.keysEnabled && deck.loaded
        sequence: "Space"
        onActivated: playControl.value = playControl.value > 0 ? 0 : 1
    }
    Shortcut {
        enabled: deck.visible && deck.keysEnabled && deck.loaded
        sequence: "Left"
        onActivated: deck.tap(jumpBack)
    }
    Shortcut {
        enabled: deck.visible && deck.keysEnabled && deck.loaded
        sequence: "Right"
        onActivated: deck.tap(jumpForward)
    }
    Repeater {
        model: 8

        Item {
            id: keyCue

            required property int index

            Skin.Hotcue {
                id: keyHotcue

                group: deck.group
                hotcueNumber: keyCue.index + 1
            }
            Shortcut {
                enabled: deck.visible && deck.keysEnabled && deck.loaded
                sequence: String(keyCue.index + 1)
                onActivated: {
                    keyHotcue.activate = 1;
                    keyHotcue.activate = 0;
                }
            }
        }
    }
}
