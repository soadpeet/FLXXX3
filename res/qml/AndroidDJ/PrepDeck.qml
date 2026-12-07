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
    // The beat grid was changed: the phrases again, a moment later.
    Timer {
        id: phrasesAgain

        interval: 1500
    }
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
    // A lane: title line, moving waveform, the whole track with intro / outro, the volume of the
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
        property var phrases: null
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

        function readPhrases() {
            lane.phrases = lane.laneUrl !== "" ? (Mixxx.TrackNotes.phrasesOf(lane.laneUrl) || null) : null;
            if (lane.phrases && !lane.phrases.bars)
                lane.phrases = null;
            if (deck.visible && lane.visible && lane.laneLoaded && !lane.phrases)
                Mixxx.TrackNotes.analyzePhrases(lane.laneGroup);
            lane.levels = [];
            if (lane.laneUrl !== "")
                Mixxx.TrackNotes.sketch(lane.laneUrl, 200);
        }
        onLaneUrlChanged: Qt.callLater(lane.readPhrases)
        onVisibleChanged: if (visible) Qt.callLater(lane.readPhrases)
        onLaneLoadedChanged: if (laneLoaded) Qt.callLater(lane.readPhrases)
        Connections {
            function onPhrasesReady(url, result) {
                if (url === lane.laneUrl)
                    lane.phrases = result;
            }
            function onSketchReady(url, levels) {
                if (url === lane.laneUrl)
                    lane.levels = levels;
            }

            target: Mixxx.TrackNotes
        }
        Connections {
            // The beat grid of this deck was changed (buttons below): the phrases again.
            function onTriggered() {
                if (lane.chosen)
                    Mixxx.TrackNotes.analyzePhrases(lane.laneGroup);
            }

            target: phrasesAgain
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

        // The whole track: a click jumps there. Intro (green) and outro (orange) of the phrases.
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

            Item {
                anchors.fill: parent
                visible: !!lane.phrases && !!lane.phrases.bars && laneDuration.value > 0

                readonly property real total: laneDuration.value
                readonly property real introEnd: visible && lane.phrases.introBars > 0 ? lane.phrases.barStart[lane.phrases.introBars] / total : 0
                readonly property real outroStart: visible ? lane.phrases.barStart[lane.phrases.outroStart] / total : 1
                readonly property real musicEnd: visible ? lane.phrases.barStart[lane.phrases.endBar] / total : 1

                Rectangle {
                    color: Qt.rgba(0.24, 0.86, 0.52, 0.16)
                    height: parent.height
                    visible: parent.introEnd > 0
                    width: parent.width * parent.introEnd
                }
                Rectangle {
                    color: Qt.rgba(1, 0.48, 0.1, 0.18)
                    height: parent.height
                    width: parent.width * Math.max(0, parent.musicEnd - parent.outroStart)
                    x: parent.width * parent.outroStart
                }
                Rectangle {
                    color: "#3ddc84"
                    height: parent.height
                    visible: parent.introEnd > 0
                    width: 2
                    x: parent.width * parent.introEnd - 1
                }
                Rectangle {
                    color: deck.player.accent
                    height: parent.height
                    width: 2
                    x: parent.width * parent.outroStart - 1
                }
                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: Math.round(deck.u * 0.2)
                    anchors.top: parent.top
                    color: "#c8c8d0"
                    font.pixelSize: Math.round(deck.f * 0.5)
                    style: Text.Outline
                    styleColor: "#000000"
                    text: lane.phrases ? "intro " + lane.phrases.introBars + " · outro " + lane.phrases.outroBars + (lane.phrases.sure < 0.3 ? " ?" : "") : ""
                }
            }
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
                    onPressed: {
                        deck.tap(gridEarlier);
                        phrasesAgain.restart();
                    }
                }
                DeckButton {
                    text: "GRID ▶"
                    onPressed: {
                        deck.tap(gridLater);
                        phrasesAgain.restart();
                    }
                }
                DeckButton {
                    text: "1 HERE"
                    onPressed: {
                        deck.tap(gridHere);
                        phrasesAgain.restart();
                    }
                }
                DeckButton {
                    text: "BPM ½"
                    onPressed: {
                        deck.tap(bpmHalve);
                        phrasesAgain.restart();
                    }
                }
                DeckButton {
                    text: "BPM ×2"
                    onPressed: {
                        deck.tap(bpmDouble);
                        phrasesAgain.restart();
                    }
                }
                DeckButton {
                    text: "UNDO"
                    onPressed: {
                        deck.tap(gridUndo);
                        phrasesAgain.restart();
                    }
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
