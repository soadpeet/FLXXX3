import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls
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
    // The deck that plays (2 DECKS: the chosen one).
    property string group: "[Channel1]"
    // PREPARATION with one deck or with deck 1 and deck 2.
    property bool twoDecks: Mixxx.Config.androidSetting("prep_two_decks", "0") === "1"
    onTwoDecksChanged: {
        Mixxx.Config.setAndroidSetting("prep_two_decks", twoDecks ? "1" : "0");
        // 1 DECK: the deck that is not shown does not go on playing.
        if (!twoDecks)
            (deck.group === "[Channel1]" ? hiddenPlay2 : hiddenPlay1).value = 0;
    }
    Mixxx.ControlProxy { id: hiddenPlay1; group: "[Channel1]"; key: "play" }
    Mixxx.ControlProxy { id: hiddenPlay2; group: "[Channel2]"; key: "play" }
    // 2 DECKS: the deck the buttons work on (it becomes the deck of the player).
    function chooseDeck(group) {
        deck.player.activeGroup = group;
    }
    readonly property real u: player.u
    readonly property real f: player.f
    readonly property var track: deckPlayer ? deckPlayer.currentTrack : null
    readonly property var deckPlayer: Mixxx.PlayerManager.getPlayer(group)
    readonly property bool loaded: trackLoaded.value > 0
    // Keys work while nothing else (a menu, a dialog) is open.
    property bool keysEnabled: true
    readonly property bool keysFree: keysEnabled && !colorPopup.opened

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

    implicitHeight: buttonRow.y + buttonRow.height + Math.round(u * (twoDecks ? 0.4 : 0.7))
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

    // ---- the decks: one lane (1 DECK) or deck 1 and deck 2 on top of each other (2 DECKS) ----
    // A lane: title line, moving waveform, the whole track, the volume of the
    // deck (left edge; LOW when its low end is killed). 2 DECKS: a click on the title line chooses
    // the deck the buttons below work on (and where a track from the list goes).
    component Lane: Item {
        id: lane

        property string laneGroup: "[Channel1]"
        readonly property bool chosen: !deck.twoDecks || lane.laneGroup === deck.group
        readonly property var lanePlayer: Mixxx.PlayerManager.getPlayer(lane.laneGroup)
        readonly property var laneTrack: lanePlayer ? lanePlayer.currentTrack : null
        readonly property bool laneLoaded: laneLoadedControl.value > 0
        readonly property string laneUrl: laneTrack && laneTrack.trackLocationUrl ? String(laneTrack.trackLocationUrl) : ""
        readonly property real laneElapsed: laneDuration.value * lanePosition.value
        property var levels: []
        // The key as the library shows it (Camelot from rekordbox), else the one of the deck.
        readonly property string keyText: {
            if (lane.laneUrl === "")
                return "";
            let wanted = lane.laneUrl;
            try {
                wanted = decodeURIComponent(wanted);
            } catch (e) {}
            for (const entry of deck.player.queue) {
                let url = String(entry.url);
                try {
                    url = decodeURIComponent(url);
                } catch (e) {}
                if (url === wanted)
                    return deck.player.keyTextOf(entry.info);
            }
            return lane.laneTrack ? String(lane.laneTrack.keyText || "") : "";
        }

        function readSketch() {
            lane.levels = [];
            if (lane.laneUrl !== "")
                Mixxx.TrackNotes.sketch(lane.laneUrl, 200);
        }
        onLaneUrlChanged: Qt.callLater(lane.readSketch)
        onVisibleChanged: if (visible) Qt.callLater(lane.readSketch)
        onLaneLoadedChanged: if (laneLoaded) Qt.callLater(lane.readSketch)
        Connections {
            function onSketchReady(url, levels) {
                if (url === lane.laneUrl)
                    lane.levels = levels;
            }

            target: Mixxx.TrackNotes
        }

        Mixxx.ControlProxy { id: laneLoadedControl; group: lane.laneGroup; key: "track_loaded" }
        Mixxx.ControlProxy { id: lanePosition; group: lane.laneGroup; key: "playposition" }
        Mixxx.ControlProxy { id: laneDuration; group: lane.laneGroup; key: "duration" }
        Mixxx.ControlProxy { id: laneBpm; group: lane.laneGroup; key: "bpm" }
        Mixxx.ControlProxy { id: lanePlay; group: lane.laneGroup; key: "play" }
        Mixxx.ControlProxy { id: laneVolume; group: lane.laneGroup; key: "volume" }
        Mixxx.ControlProxy { id: laneLowKill; group: "[EqualizerRack1_" + lane.laneGroup + "_Effect1]"; key: "button_parameter1" }
        Mixxx.ControlProxy { id: laneMidKill; group: "[EqualizerRack1_" + lane.laneGroup + "_Effect1]"; key: "button_parameter2" }

        height: laneOverview.y + laneOverview.height + Math.round(deck.u * (deck.twoDecks ? 0.15 : 0.3))
        width: parent ? parent.width : 0

        // The chosen deck (2 DECKS): a light band behind it.
        Rectangle {
            anchors.fill: parent
            color: deck.twoDecks && lane.chosen ? Qt.rgba(1, 1, 1, 0.035) : "transparent"
        }
        // Volume of the deck.
        Rectangle {
            id: volumeBar

            anchors.bottom: laneOverview.bottom
            anchors.left: parent.left
            anchors.leftMargin: Math.round(deck.u * 0.25)
            anchors.top: laneTitle.top
            color: Qt.rgba(1, 1, 1, 0.08)
            radius: 2
            width: Math.round(deck.u * 0.3)

            Rectangle {
                anchors.bottom: parent.bottom
                color: lanePlay.value > 0 ? "#3ddc84" : "#5a5a64"
                height: parent.height * Math.max(0, Math.min(1, laneVolume.value))
                radius: 2
                width: parent.width
            }
        }

        Item {
            id: laneTitle

            height: Math.round(deck.u * (deck.twoDecks ? 1.5 : 2.4))

            anchors {
                left: parent.left
                leftMargin: Math.round(deck.u * 0.8)
                right: parent.right
                rightMargin: Math.round(deck.u * 0.8)
                top: parent.top
            }

            Rectangle {
                id: deckBadge

                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                border.color: lane.chosen ? deck.player.accent : "#3a3a44"
                color: lane.chosen ? Qt.rgba(1, 0.48, 0.1, 0.2) : "transparent"
                height: Math.round(deck.u * 1.1)
                radius: Math.round(deck.u * 0.25)
                visible: deck.twoDecks
                width: height

                Text {
                    anchors.centerIn: parent
                    color: "#ffffff"
                    font.pixelSize: Math.round(deck.f * 0.65)
                    font.weight: Font.DemiBold
                    text: lane.laneGroup === "[Channel1]" ? "1" : "2"
                }
            }
            Text {
                anchors.left: deck.twoDecks ? deckBadge.right : parent.left
                anchors.leftMargin: deck.twoDecks ? Math.round(deck.u * 0.5) : 0
                anchors.right: laneInfo.left
                anchors.rightMargin: deck.u
                anchors.verticalCenter: parent.verticalCenter
                color: lane.laneLoaded ? "#ffffff" : "#8a8a96"
                elide: Text.ElideRight
                font.pixelSize: Math.round(deck.f * (deck.twoDecks ? 0.78 : 0.9))
                font.weight: Font.DemiBold
                text: lane.laneLoaded && lane.laneTrack ? (lane.laneTrack.title || "?") + (lane.laneTrack.artist ? "   ·   " + lane.laneTrack.artist : "")
                                                        : (deck.twoDecks ? "empty  ·  click here, then a track in the list" : "PREPARATION  ·  click a track to load it")
            }
            Text {
                id: laneInfo

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                color: "#c8c8d0"
                font.family: "monospace"
                font.pixelSize: Math.round(deck.f * (deck.twoDecks ? 0.7 : 0.8))
                text: lane.laneLoaded ? (laneLowKill.value > 0 ? (laneMidKill.value > 0 ? "LOW+MID KILL   " : "LOW KILL   ") : "") + laneBpm.value.toFixed(2) + " BPM   " + lane.keyText + "   "
                                        + deck.timeText(lane.laneElapsed) + " / -" + deck.timeText(laneDuration.value - lane.laneElapsed) : ""
            }
            MouseArea {
                anchors.fill: parent
                enabled: deck.twoDecks
                onClicked: deck.chooseDeck(lane.laneGroup)
            }
        }

        // Moving waveform (2 DECKS: both at the same place, so the beats can be seen together).
        Rectangle {
            id: laneWave

            clip: true
            color: "#060608"
            height: Math.round(deck.u * (deck.twoDecks ? 2.9 : 6.5))

            anchors {
                left: parent.left
                leftMargin: Math.round(deck.u * 0.8)
                right: parent.right
                top: laneTitle.bottom
            }

            Skin.WaveformDisplay {
                anchors.fill: parent
                group: lane.laneGroup
                visible: lane.laneLoaded
            }
        }

        // The whole track: a click jumps there.
        DJ.PlayerWaveform {
            id: laneOverview

            active: lane.laneLoaded
            height: Math.round(deck.u * (deck.twoDecks ? 0.9 : 1.6))
            levels: lane.laneLoaded ? lane.levels : []
            player: deck.player
            position: lanePosition.value
            restColor: "#4a4a54"

            anchors {
                left: parent.left
                leftMargin: Math.round(deck.u * 0.8)
                right: parent.right
                rightMargin: Math.round(deck.u * 0.8)
                top: laneWave.bottom
                topMargin: Math.round(deck.u * 0.2)
            }

            onSeek: position => lanePosition.value = position
        }
    }

    Column {
        id: lanes

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top

        Lane {
            laneGroup: deck.twoDecks ? "[Channel1]" : deck.group
        }
        Lane {
            laneGroup: "[Channel2]"
            visible: deck.twoDecks
        }
    }
    // ---- buttons ----
    component DeckButton: Rectangle {
        id: button

        property string text: ""
        property string tip: ""
        property bool lit: false
        // Works also without a track (1 DECK / 2 DECKS).
        property bool always: false
        property color litColor: deck.player.accent
        signal pressed
        signal released
        signal rightClicked

        border.color: lit ? litColor : "#3a3a44"
        border.width: 1
        color: buttonArea.pressed ? "#2e2e38" : (lit ? Qt.rgba(litColor.r, litColor.g, litColor.b, 0.22) : (buttonArea.containsMouse ? "#22222a" : "#16161b"))
        height: Math.round(deck.u * (deck.twoDecks ? 1.7 : 2.2))
        opacity: deck.loaded || button.always ? 1 : 0.4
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
            enabled: deck.loaded || button.always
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
        // 2 DECKS: no group names (room for the list).
        visible: !deck.twoDecks
        color: "#6e6e78"
        font.letterSpacing: 1
        font.pixelSize: Math.round(deck.f * 0.5)
    }

    // A narrow window: the groups go on below each other.
    Flow {
        id: buttonRow

        spacing: Math.round(deck.u * (deck.twoDecks ? 0.9 : 1.4))

        anchors {
            left: parent.left
            leftMargin: Math.round(deck.u * 0.8)
            right: parent.right
            rightMargin: Math.round(deck.u * 0.8)
            top: lanes.bottom
            topMargin: Math.round(deck.u * (deck.twoDecks ? 0.3 : 0.6))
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
                text: "DECKS"
            }
            Row {
                spacing: Math.round(deck.u * 0.3)

                DeckButton {
                    always: true
                    lit: !deck.twoDecks
                    text: "1 DECK"
                    onPressed: deck.twoDecks = false
                }
                DeckButton {
                    always: true
                    lit: deck.twoDecks
                    text: "2 DECKS"
                    onPressed: deck.twoDecks = true
                }
            }
        }
        Column {
            spacing: Math.round(deck.u * 0.2)

            Group {
                text: "HOT CUES  (click: set / jump, right click: delete, corner: colour)"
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
                        // The colour of the hot cue: a click opens the colours of rekordbox.
                        Rectangle {
                            anchors.bottom: parent.bottom
                            anchors.margins: Math.round(deck.u * 0.18)
                            anchors.right: parent.right
                            border.color: colorArea.containsMouse ? "#ffffff" : Qt.rgba(0, 0, 0, 0.6)
                            border.width: 1
                            color: cue.color
                            height: width
                            radius: Math.round(width * 0.25)
                            visible: cue.isSet
                            width: Math.round(deck.u * 0.65)

                            MouseArea {
                                id: colorArea

                                anchors.fill: parent
                                anchors.margins: -Math.round(deck.u * 0.15)
                                hoverEnabled: true
                                onClicked: colorPopup.openFor(pad, pad.index + 1)
                            }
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

    // ---- colour of a hot cue (the 16 colours of rekordbox; Reset: none) ----
    Popup {
        id: colorPopup

        property int hotcue: 1
        readonly property var colors: [0xDE44CF, 0xB432FF, 0xAA72FF, 0x6473FF, 0x305AFF, 0x50B4FF, 0x00E0FF, 0x1FA392, 0x10B176, 0x28E214, 0xA5E116, 0xB4BE04, 0xC3AF04, 0xE0641B, 0xE62828, 0xFF127B]
        // The colour FLXXX3 gives a hot cue without one (rekordbox: no colour).
        readonly property int noColor: 0xFF8000
        readonly property int cell: Math.round(deck.u * 1.5)

        function hex(value) {
            return "#" + value.toString(16).padStart(6, "0");
        }
        function openFor(item, number) {
            colorPopup.hotcue = number;
            const point = item.mapToItem(deck, 0, item.height);
            colorPopup.x = Math.max(0, Math.min(point.x, deck.width - colorPopup.implicitWidth));
            colorPopup.y = point.y + Math.round(deck.u * 0.2);
            colorPopup.open();
        }

        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        dim: false
        modal: true
        padding: Math.round(deck.u * 0.5)

        background: Rectangle {
            border.color: "#3a3a44"
            border.width: 1
            color: "#1c1c22"
            radius: Math.round(deck.u * 0.3)
        }

        Mixxx.ControlProxy {
            id: popupColor

            group: deck.group
            key: "hotcue_" + colorPopup.hotcue + "_color"
        }

        Column {
            spacing: Math.round(deck.u * 0.35)

            Grid {
                columns: 4
                spacing: Math.round(deck.u * 0.3)

                Repeater {
                    model: colorPopup.colors

                    Rectangle {
                        required property int modelData

                        border.color: "#ffffff"
                        border.width: Math.round(popupColor.value) === modelData ? 2 : 0
                        color: colorPopup.hex(modelData)
                        height: colorPopup.cell
                        radius: Math.round(deck.u * 0.15)
                        width: colorPopup.cell

                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                popupColor.value = parent.modelData;
                                colorPopup.close();
                            }
                        }
                    }
                }
            }
            Text {
                color: resetArea.containsMouse ? "#d4d4dc" : "#6e6e78"
                font.pixelSize: Math.round(deck.f * 0.62)
                text: "Reset"

                MouseArea {
                    id: resetArea

                    anchors.fill: parent
                    anchors.margins: -Math.round(deck.u * 0.2)
                    hoverEnabled: true
                    onClicked: {
                        popupColor.value = colorPopup.noColor;
                        colorPopup.close();
                    }
                }
            }
        }
    }

    // ---- keyboard (also without a DJ mixer) ----
    Shortcut {
        enabled: deck.visible && deck.keysFree && deck.loaded
        sequence: "Space"
        onActivated: playControl.value = playControl.value > 0 ? 0 : 1
    }
    Shortcut {
        enabled: deck.visible && deck.keysFree && deck.loaded
        sequence: "Left"
        onActivated: deck.tap(jumpBack)
    }
    Shortcut {
        enabled: deck.visible && deck.keysFree && deck.loaded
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
                enabled: deck.visible && deck.keysFree && deck.loaded
                sequence: String(keyCue.index + 1)
                onActivated: {
                    keyHotcue.activate = 1;
                    keyHotcue.activate = 0;
                }
            }
        }
    }
}
