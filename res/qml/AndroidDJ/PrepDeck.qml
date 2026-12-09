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
// (SPACE play / pause, 1-8 or NUM 1-8 hot cues A-H, M memory cue, Q quantize, LEFT / RIGHT
// beat jump). A track dragged from the list onto a waveform is loaded there. The moving
// waveform: drag with the left mouse button, zoom with the wheel. Hot cues and memory cues get
// colours (hot cues) and names; everything goes to rekordbox like the cues themselves.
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
        if (deck.player.activeGroup === group)
            return;
        deck.player.activeGroup = group;
        deck.refreshCues();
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
    // Beat jump back, but not in front of the first beat of the track (there it stops).
    function jumpBackward() {
        const first = deck.track ? deck.track.firstBeatSeconds() : -1;
        if (first < 0 || !(bpmControl.value > 0) || !(durationControl.value > 0)) {
            deck.tap(jumpBack);
            return;
        }
        const target = deck.elapsed - jumpSize.value * 60 / bpmControl.value;
        if (target >= first - 0.005)
            deck.tap(jumpBack);
        else if (deck.elapsed > first + 0.005)
            positionControl.value = first / durationControl.value;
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
    Mixxx.ControlProxy { id: quantizeControl; group: deck.group; key: "quantize" }
    Mixxx.ControlProxy { id: loaded1; group: "[Channel1]"; key: "track_loaded" }
    Mixxx.ControlProxy { id: loaded2; group: "[Channel2]"; key: "track_loaded" }
    function loadedOf(group) {
        return (group === "[Channel2]" ? loaded2 : loaded1).value > 0;
    }
    // Dragging a track from the list: the deck under the mouse (shown framed), "" elsewhere.
    property string dropGroup: ""
    function groupAt(x, y) {
        if (x < 0 || x > deck.width || y < 0 || y > deck.height)
            return "";
        if (!deck.twoDecks)
            return deck.group;
        return y < lanes.y + lanes.children[0].height + 1 ? "[Channel1]" : (y < cueBand.y ? "[Channel2]" : "");
    }

    implicitHeight: buttonRow.y + buttonRow.height + Math.round(u * 0.3)
    readonly property real elapsed: durationControl.value * positionControl.value

    // ---- cues of the deck (hot cues 0-7 on the pads, memory cues from index 16) ----
    readonly property int firstMemory: 16
    readonly property int memorySlots: 20
    readonly property color memoryColor: "#e03030"
    property var cues: []
    readonly property var memoryCues: cues.filter(c => c.index >= firstMemory)
    function refreshCues() {
        deck.cues = deck.track && deck.loaded ? deck.track.cueList() : [];
    }
    function cueOf(index) {
        for (const c of deck.cues) {
            if (c.index === index)
                return c;
        }
        return null;
    }
    // The memory cue at the play position (a little room), or null.
    function memoryHere() {
        for (const c of deck.memoryCues) {
            if (Math.abs(c.position - deck.elapsed) < 0.05)
                return c;
        }
        return null;
    }
    function callMemory(forward) {
        const now = deck.elapsed;
        const list = deck.memoryCues;
        let target = null;
        if (forward) {
            target = list.find(c => c.position > now + 0.05) || null;
        } else {
            for (const c of list) {
                if (c.position < now - 0.05)
                    target = c;
            }
        }
        if (target)
            memorySlots.itemAt(target.index - deck.firstMemory).go();
    }
    function setMemory() {
        if (deck.memoryHere())
            return;
        const used = deck.memoryCues.map(c => c.index);
        for (let i = 0; i < deck.memorySlots; ++i) {
            if (used.indexOf(deck.firstMemory + i) < 0) {
                memorySlots.itemAt(i).make();
                return;
            }
        }
    }
    onTrackChanged: Qt.callLater(deck.refreshCues)
    onLoadedChanged: Qt.callLater(deck.refreshCues)
    Connections {
        function onCuesChanged() {
            Qt.callLater(deck.refreshCues);
        }

        ignoreUnknownSignals: true
        target: deck.track
    }
    // The controls of the memory cue slots (hotcue_17 ... hotcue_36).
    Item {
        visible: false

        Repeater {
            id: memorySlots

            model: deck.memorySlots

            Item {
                id: slot

                required property int index
                readonly property int number: deck.firstMemory + index + 1

                function make() {
                    setControl.value = 1;
                    setControl.value = 0;
                    colorControl.value = 0xe03030;
                }
                function go() {
                    gotoControl.value = 1;
                    gotoControl.value = 0;
                }
                function remove() {
                    clearControl.value = 1;
                    clearControl.value = 0;
                }

                Mixxx.ControlProxy { id: setControl; group: deck.group; key: "hotcue_" + slot.number + "_set" }
                Mixxx.ControlProxy { id: gotoControl; group: deck.group; key: "hotcue_" + slot.number + "_goto" }
                Mixxx.ControlProxy { id: clearControl; group: deck.group; key: "hotcue_" + slot.number + "_clear" }
                Mixxx.ControlProxy { id: colorControl; group: deck.group; key: "hotcue_" + slot.number + "_color" }
            }
        }
    }
    // Loops (a loop that is on goes onto an empty hot cue pad as a hot loop).
    Mixxx.ControlProxy { id: loopEnabled; group: deck.group; key: "loop_enabled" }
    Mixxx.ControlProxy { id: reloopToggle; group: deck.group; key: "reloop_toggle" }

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
    // A moving waveform as in the DJ mode (2 DECKS: deck 1 and deck 2 on top of each other, so
    // the beats can be seen together). The left mouse button moves the track, the wheel zooms.
    component Lane: Rectangle {
        id: lane

        property string laneGroup: "[Channel1]"
        readonly property bool chosen: !deck.twoDecks || lane.laneGroup === deck.group
        readonly property bool laneLoaded: laneLoadedControl.value > 0

        Mixxx.ControlProxy { id: laneLoadedControl; group: lane.laneGroup; key: "track_loaded" }

        border.color: deck.dropGroup === lane.laneGroup ? deck.player.accent : "transparent"
        border.width: 2
        clip: true
        color: "#000000"
        width: parent ? parent.width : 0

        Skin.WaveformDisplay {
            anchors.fill: parent
            anchors.margins: 2
            group: lane.laneGroup
            mouseScrub: true
            visible: lane.laneLoaded

            onScrubStarted: deck.chooseDeck(lane.laneGroup)
        }
        Text {
            anchors.centerIn: parent
            color: "#6e6e78"
            font.pixelSize: Math.round(deck.f * 0.7)
            text: deck.twoDecks ? "DECK " + (lane.laneGroup === "[Channel1]" ? "1" : "2") + "  ·  drag a track here"
                                : "PREPARATION  ·  click a track or drag it here"
            visible: !lane.laneLoaded
        }
        // 2 DECKS: the number of the deck, framed while it is the one the buttons work on.
        Rectangle {
            border.color: lane.chosen ? deck.player.accent : "#3a3a44"
            color: lane.chosen ? Qt.rgba(1, 0.48, 0.1, 0.25) : Qt.rgba(0, 0, 0, 0.6)
            height: Math.round(deck.u * 1.1)
            radius: Math.round(deck.u * 0.2)
            visible: deck.twoDecks
            width: height
            x: Math.round(deck.u * 0.3)
            y: Math.round(deck.u * 0.3)

            Text {
                anchors.centerIn: parent
                color: "#ffffff"
                font.pixelSize: Math.round(deck.f * 0.65)
                font.weight: Font.DemiBold
                text: lane.laneGroup === "[Channel1]" ? "1" : "2"
            }
            MouseArea {
                anchors.fill: parent
                onClicked: deck.chooseDeck(lane.laneGroup)
            }
        }
    }
    // A hot cue pad below the waveform as in the DJ mode (A-H): click sets / jumps (held: plays
    // from there), right click deletes, the corner opens colour and name.
    component CueCell: Rectangle {
        id: cell

        required property string cellGroup
        required property int index
        readonly property bool ownDeck: cell.cellGroup === deck.group
        readonly property var cueInfo: cue.isSet && ownDeck ? deck.cueOf(index) : null
        readonly property string name: cueInfo ? (cueInfo.label || (cueInfo.end >= 0 ? "LOOP" : "")) : ""

        border.color: cue.isSet ? cue.color : "#3a3a3a"
        border.width: 1
        color: cellArea.pressed ? "#2e2e38" : (cue.isSet ? Qt.alpha(cue.color, 0.35) : (cellArea.containsMouse ? "#24242a" : "#1c1c1c"))
        radius: 2

        Skin.Hotcue {
            id: cue

            group: cell.cellGroup
            hotcueNumber: cell.index + 1
        }
        Row {
            anchors.left: parent.left
            anchors.leftMargin: Math.round(deck.u * 0.3)
            anchors.right: parent.right
            anchors.rightMargin: Math.round(deck.u * 1.0)
            anchors.verticalCenter: parent.verticalCenter
            spacing: Math.round(deck.u * 0.35)

            Text {
                id: letter

                color: cue.isSet ? "#ffffff" : "#6a6a6a"
                font.bold: true
                font.pixelSize: Math.max(9, Math.round(cell.height * 0.45))
                text: String.fromCharCode(65 + cell.index)
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: "#e8e8ee"
                elide: Text.ElideRight
                font.pixelSize: Math.max(8, Math.round(cell.height * 0.32))
                text: cell.name
                width: parent.width - letter.width - parent.spacing
            }
        }
        MouseArea {
            id: cellArea

            acceptedButtons: Qt.LeftButton | Qt.RightButton
            anchors.fill: parent
            enabled: deck.loadedOf(cell.cellGroup)
            hoverEnabled: true
            onPressed: mouse => {
                deck.chooseDeck(cell.cellGroup);
                if (mouse.button === Qt.LeftButton)
                    cue.activate = 1;
            }
            onReleased: mouse => {
                if (mouse.button === Qt.LeftButton) {
                    cue.activate = 0;
                } else {
                    cue.clear = 1;
                    cue.clear = 0;
                }
            }
        }
        // Colour and name of the hot cue.
        Rectangle {
            anchors.margins: Math.round(deck.u * 0.2)
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            border.color: colorArea.containsMouse ? "#ffffff" : Qt.rgba(0, 0, 0, 0.6)
            border.width: 1
            color: cue.color
            height: width
            radius: Math.round(width * 0.25)
            visible: cue.isSet
            width: Math.round(Math.min(cell.height * 0.45, deck.u * 0.7))

            MouseArea {
                id: colorArea

                anchors.fill: parent
                anchors.margins: -Math.round(deck.u * 0.15)
                hoverEnabled: true
                onClicked: {
                    deck.chooseDeck(cell.cellGroup);
                    colorPopup.openFor(cell, cell.index);
                }
            }
        }
    }

    // ---- header: the track, the buttons of the player (they are not at the bottom in
    // PREPARATION), time, BPM, key and the volume ----
    Mixxx.ControlProxy { id: headerVolume; group: deck.group; key: "volume" }
    readonly property string keyText: {
        if (!deck.track)
            return "";
        let wanted = String(deck.track.trackLocationUrl || "");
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
        return String(deck.track.keyText || "");
    }
    component HeadButton: Item {
        id: headButton

        property string icon: ""
        property bool on: false
        property bool main: false
        signal clicked

        height: Math.round(deck.u * (main ? 2.3 : 1.7))
        width: height

        Rectangle {
            anchors.fill: parent
            color: headButton.main ? (headArea.pressed ? Qt.darker(deck.player.accent, 1.2) : headArea.containsMouse ? Qt.lighter(deck.player.accent, 1.1) : deck.player.accent)
                                   : (headArea.containsMouse ? Qt.rgba(1, 1, 1, 0.08) : "transparent")
            radius: width / 2
        }
        DJ.PlayerIcon {
            anchors.centerIn: parent
            color: headButton.main ? "#111111" : (headButton.on ? deck.player.accent : (headArea.containsMouse ? "#ffffff" : "#c8c8d0"))
            height: Math.round(parent.height * (headButton.main ? 0.42 : 0.56))
            name: headButton.icon
            width: height
        }
        MouseArea {
            id: headArea

            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            hoverEnabled: true
            onClicked: headButton.clicked()
        }
    }
    Item {
        id: header

        anchors.left: parent.left
        anchors.leftMargin: Math.round(deck.u * 0.8)
        anchors.right: parent.right
        anchors.rightMargin: Math.round(deck.u * 0.8)
        anchors.top: parent.top
        height: Math.round(deck.u * 2.5)

        Column {
            anchors.left: parent.left
            anchors.right: headButtons.left
            anchors.rightMargin: deck.u
            anchors.verticalCenter: parent.verticalCenter

            Text {
                color: deck.loaded ? "#ffffff" : "#8a8a96"
                elide: Text.ElideRight
                font.pixelSize: Math.round(deck.f * 0.85)
                font.weight: Font.DemiBold
                text: deck.loaded && deck.track ? (deck.track.title || "?") : "PREPARATION"
                width: parent.width
            }
            Text {
                color: "#a6a6b0"
                elide: Text.ElideRight
                font.pixelSize: Math.round(deck.f * 0.65)
                text: deck.loaded && deck.track ? (deck.twoDecks ? "DECK " + (deck.group === "[Channel2]" ? "2" : "1") + "  ·  " : "") + (deck.track.artist || "")
                                                : "click or drag a track"
                width: parent.width
            }
        }
        Row {
            id: headButtons

            anchors.centerIn: parent
            spacing: Math.round(deck.u * 0.7)

            HeadButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "shuffle"
                on: deck.player.shuffle
                onClicked: deck.player.shuffle = !deck.player.shuffle
            }
            HeadButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "prev"
                onClicked: deck.player.previous()
            }
            HeadButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: playControl.value > 0 ? "pause" : "play"
                main: true
                onClicked: if (deck.loaded) playControl.value = playControl.value > 0 ? 0 : 1
            }
            HeadButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "next"
                onClicked: deck.player.next(false)
            }
            HeadButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "repeat"
                on: deck.player.repeat
                onClicked: deck.player.repeat = !deck.player.repeat
            }
        }
        Row {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: Math.round(deck.u * 0.9)

            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: "#c8c8d0"
                font.family: "monospace"
                font.pixelSize: Math.round(deck.f * 0.75)
                text: deck.loaded ? deck.timeText(deck.elapsed) + " / -" + deck.timeText(durationControl.value - deck.elapsed) : ""
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: "#a6a6b0"
                font.pixelSize: Math.round(deck.f * 0.75)
                text: deck.loaded && bpmControl.value > 0 ? bpmControl.value.toFixed(2) + " BPM" : ""
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: "#ffffff"
                font.pixelSize: Math.round(deck.f * 0.9)
                font.weight: Font.Bold
                text: deck.loaded ? deck.keyText : ""
            }
            DJ.PlayerIcon {
                anchors.verticalCenter: parent.verticalCenter
                color: "#c8c8d0"
                height: Math.round(deck.u * 1.1)
                level: headerVolume.value <= 0.001 ? 0 : (headerVolume.value < 0.34 ? 1 : (headerVolume.value < 0.67 ? 2 : 3))
                name: "volume"
                width: height
            }
            Item {
                anchors.verticalCenter: parent.verticalCenter
                height: Math.round(deck.u * 1.0)
                width: Math.round(deck.u * 5)

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    color: Qt.rgba(1, 1, 1, 0.14)
                    height: 3
                    radius: 1.5
                    width: parent.width

                    Rectangle {
                        color: "#e6e6ea"
                        height: parent.height
                        radius: height / 2
                        width: parent.width * Math.max(0, Math.min(1, headerVolume.value))
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onPositionChanged: mouse => {
                        if (pressed)
                            headerVolume.value = Math.max(0, Math.min(1, mouse.x / width));
                    }
                    onPressed: mouse => headerVolume.value = Math.max(0, Math.min(1, mouse.x / width))
                    onWheel: wheel => headerVolume.value = Math.max(0, Math.min(1, headerVolume.value + (wheel.angleDelta.y / 120) * 0.05))
                }
            }
        }
    }

    // ---- top: the waveforms, the hot cue pads, the deck panels of the DJ mode and the buttons ----
    Column {
        id: lanes

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: header.bottom
        spacing: 2

        Lane {
            height: Math.round(deck.u * (deck.twoDecks ? 3.0 : 5.2))
            laneGroup: deck.twoDecks ? "[Channel1]" : deck.group
        }
        Lane {
            height: Math.round(deck.u * 3.0)
            laneGroup: "[Channel2]"
            visible: deck.twoDecks
        }
        // Hot cues A-H of each deck (2 DECKS: side by side, like the DJ mode).
        Row {
            id: cueBand

            height: Math.round(deck.u * 1.25)
            spacing: 2
            width: parent.width

            Repeater {
                model: deck.twoDecks ? ["[Channel1]", "[Channel2]"] : [deck.group]

                Row {
                    id: cueRow

                    required property string modelData

                    height: cueBand.height
                    spacing: 2
                    width: (cueBand.width - 2 * (deck.twoDecks ? 1 : 0)) / (deck.twoDecks ? 2 : 1)

                    Repeater {
                        model: 8

                        CueCell {
                            cellGroup: cueRow.modelData
                            height: cueRow.height
                            width: (cueRow.width - 2 * 7) / 8
                        }
                    }
                }
            }
        }
    }
    // The whole track of each deck with its cues (a click jumps there; 2 DECKS: side by side).
    Row {
        id: overviewRow

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: lanes.bottom
        anchors.topMargin: 2
        height: Math.round(deck.u * (deck.twoDecks ? 1.5 : 1.9))
        spacing: 2

        Repeater {
            model: deck.twoDecks ? ["[Channel1]", "[Channel2]"] : [deck.group]

            Skin.WaveformOverview {
                required property string modelData

                alwaysInteractive: true
                backgroundColor: "#000000"
                group: modelData
                height: overviewRow.height
                width: (overviewRow.width - (deck.twoDecks ? 2 : 0)) / (deck.twoDecks ? 2 : 1)
            }
        }
    }
    // ---- buttons ----
    component DeckButton: Rectangle {
        id: button

        property string text: ""
        // A second, small line (e.g. the name of a cue).
        property string subText: ""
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
        height: Math.round(deck.u * 1.45)
        opacity: deck.loaded || button.always ? 1 : 0.4
        radius: Math.round(deck.u * 0.3)
        width: Math.max(Math.round(deck.u * 2.0), buttonText.implicitWidth + Math.round(deck.u * 0.9))

        ToolTip.delay: 600
        ToolTip.text: button.tip
        ToolTip.visible: button.tip !== "" && buttonArea.containsMouse

        Column {
            anchors.centerIn: parent
            width: parent.width - Math.round(deck.u * 0.4)

            Text {
                id: buttonText

                anchors.horizontalCenter: parent.horizontalCenter
                color: button.lit ? "#ffffff" : "#d4d4dc"
                font.pixelSize: Math.round(deck.f * 0.58)
                font.weight: Font.DemiBold
                text: button.text
            }
            Text {
                color: "#c8c8d0"
                elide: Text.ElideRight
                font.pixelSize: Math.round(deck.f * 0.46)
                horizontalAlignment: Text.AlignHCenter
                text: button.subText
                visible: button.subText !== ""
                width: parent.width
            }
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
        // No group names (the buttons say what they do; room for the list).
        visible: false
        color: "#6e6e78"
        font.letterSpacing: 1
        font.pixelSize: Math.round(deck.f * 0.5)
    }

    // A narrow window: the groups go on below each other.
    Flow {
        id: buttonRow

        spacing: Math.round(deck.u * 0.5)

        anchors {
            left: parent.left
            leftMargin: Math.round(deck.u * 0.8)
            right: parent.right
            rightMargin: Math.round(deck.u * 0.8)
            top: overviewRow.bottom
            topMargin: Math.round(deck.u * 0.3)
        }

        Column {
            spacing: Math.round(deck.u * 0.2)

            Group {
                text: "TRANSPORT"
            }
            Row {
                spacing: Math.round(deck.u * 0.2)

                DeckButton {
                    text: "CUE"
                    onPressed: cueControl.value = 1
                    onReleased: cueControl.value = 0
                }
                DeckButton {
                    text: "◀ " + jumpSize.value
                    onPressed: deck.jumpBackward()
                }
                DeckButton {
                    text: jumpSize.value + " ▶"
                    onPressed: deck.tap(jumpForward)
                }
                DeckButton {
                    lit: quantizeControl.value > 0
                    text: "QUANTIZE"
                    tip: "Cues, loops and jumps snap to the beat (Q)"
                    onPressed: quantizeControl.value = quantizeControl.value > 0 ? 0 : 1
                }
            }
        }
        Column {
            spacing: Math.round(deck.u * 0.2)

            Group {
                text: "DECKS"
            }
            Row {
                spacing: Math.round(deck.u * 0.2)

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
                text: "LOOP"
            }
            Row {
                spacing: Math.round(deck.u * 0.2)

                Repeater {
                    model: [1, 2, 4, 8, 16]

                    DeckButton {
                        id: loopButton

                        required property int modelData

                        lit: loopActive.value > 0
                        litColor: "#3ddc84"
                        text: String(modelData)
                        tip: modelData + " beat loop on / off"
                        width: Math.round(deck.u * 1.7)
                        onPressed: deck.tap(loopToggle)

                        Mixxx.ControlProxy { id: loopToggle; group: deck.group; key: "beatloop_" + loopButton.modelData + "_toggle" }
                        Mixxx.ControlProxy { id: loopActive; group: deck.group; key: "beatloop_" + loopButton.modelData + "_enabled" }
                    }
                }
                DeckButton {
                    lit: loopEnabled.value > 0
                    litColor: "#3ddc84"
                    text: loopEnabled.value > 0 ? "EXIT" : "RELOOP"
                    onPressed: deck.tap(reloopToggle)
                }
            }
        }
        Column {
            spacing: Math.round(deck.u * 0.2)

            Group {
                text: "MEMORY CUES"
            }
            Row {
                spacing: Math.round(deck.u * 0.2)

                DeckButton {
                    lit: deck.memoryHere() !== null
                    litColor: deck.memoryColor
                    text: "MEMORY"
                    tip: "Memory cue at the play position (M)"
                    onPressed: deck.setMemory()
                }
                DeckButton {
                    text: "◀ CALL"
                    onPressed: deck.callMemory(false)
                }
                DeckButton {
                    text: "CALL ▶"
                    onPressed: deck.callMemory(true)
                }
                DeckButton {
                    opacity: deck.memoryHere() !== null ? 1 : 0.4
                    text: "DELETE"
                    tip: "Deletes the memory cue at the play position"
                    onPressed: {
                        const c = deck.memoryHere();
                        if (c)
                            memorySlots.itemAt(c.index - deck.firstMemory).remove();
                    }
                }
            }
            // The memory cues of the track: click jumps, right click deletes, corner: name.
            Flow {
                spacing: Math.round(deck.u * 0.2)
                visible: deck.memoryCues.length > 0
                width: Math.round(deck.u * 22)

                Repeater {
                    model: deck.memoryCues

                    Rectangle {
                        id: chip

                        required property var modelData
                        readonly property bool here: Math.abs(modelData.position - deck.elapsed) < 0.05

                        border.color: here ? deck.memoryColor : "#3a3a44"
                        border.width: 1
                        color: chipArea.containsMouse ? "#22222a" : "#16161b"
                        height: Math.round(deck.u * 1.3)
                        radius: Math.round(deck.u * 0.2)
                        width: chipText.implicitWidth + Math.round(deck.u * 1.6)

                        Text {
                            id: chipText

                            anchors.left: parent.left
                            anchors.leftMargin: Math.round(deck.u * 0.3)
                            anchors.verticalCenter: parent.verticalCenter
                            color: "#d4d4dc"
                            font.pixelSize: Math.round(deck.f * 0.5)
                            text: "▼ " + deck.timeText(chip.modelData.position) + (chip.modelData.end >= 0 ? " LOOP" : "") + (chip.modelData.label ? "  " + chip.modelData.label : "")
                        }
                        MouseArea {
                            id: chipArea

                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: mouse => {
                                const slot = memorySlots.itemAt(chip.modelData.index - deck.firstMemory);
                                if (mouse.button === Qt.RightButton)
                                    slot.remove();
                                else
                                    slot.go();
                            }
                        }
                        Rectangle {
                            anchors.right: parent.right
                            anchors.rightMargin: Math.round(deck.u * 0.2)
                            anchors.verticalCenter: parent.verticalCenter
                            border.color: nameArea.containsMouse ? "#ffffff" : Qt.rgba(0, 0, 0, 0.6)
                            border.width: 1
                            color: deck.memoryColor
                            height: width
                            radius: Math.round(width * 0.25)
                            width: Math.round(deck.u * 0.55)

                            MouseArea {
                                id: nameArea

                                anchors.fill: parent
                                anchors.margins: -Math.round(deck.u * 0.12)
                                hoverEnabled: true
                                onClicked: colorPopup.openFor(chip, chip.modelData.index)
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
                spacing: Math.round(deck.u * 0.2)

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

        // The cue (index of hotcue_<index + 1>); memory cues (16 and up) have no colour here.
        property int cueIndex: 0
        readonly property bool hotCue: cueIndex < deck.firstMemory
        readonly property int hotcue: cueIndex + 1
        readonly property var colors: [0xDE44CF, 0xB432FF, 0xAA72FF, 0x6473FF, 0x305AFF, 0x50B4FF, 0x00E0FF, 0x1FA392, 0x10B176, 0x28E214, 0xA5E116, 0xB4BE04, 0xC3AF04, 0xE0641B, 0xE62828, 0xFF127B]
        // The colour FLXXX3 gives a hot cue without one (rekordbox: no colour).
        readonly property int noColor: 0xFF8000
        readonly property int cell: Math.round(deck.u * 1.5)

        function hex(value) {
            return "#" + value.toString(16).padStart(6, "0");
        }
        function openFor(item, index) {
            colorPopup.cueIndex = index;
            const c = deck.cueOf(index);
            nameField.text = c ? c.label : "";
            const point = item.mapToItem(deck, 0, item.height);
            colorPopup.x = Math.max(0, Math.min(point.x, deck.width - colorPopup.implicitWidth));
            colorPopup.y = point.y + Math.round(deck.u * 0.2);
            colorPopup.open();
            nameField.forceActiveFocus();
            nameField.selectAll();
        }
        function storeName() {
            const c = deck.cueOf(colorPopup.cueIndex);
            if (deck.track && c && c.label !== nameField.text.trim())
                deck.track.setCueLabel(colorPopup.cueIndex, nameField.text);
        }

        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        dim: false
        focus: true
        modal: true
        onClosed: colorPopup.storeName()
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

            Text {
                color: "#8a8a96"
                font.letterSpacing: 1
                font.pixelSize: Math.round(deck.f * 0.5)
                text: colorPopup.hotCue ? "HOT CUE " + String.fromCharCode(65 + colorPopup.cueIndex) : "MEMORY CUE"
            }
            TextField {
                id: nameField

                color: "#ffffff"
                font.pixelSize: Math.round(deck.f * 0.62)
                maximumLength: 60
                placeholderText: "Name"
                placeholderTextColor: "#5a5a64"
                width: colorPopup.cell * 4 + Math.round(deck.u * 0.3) * 3

                background: Rectangle {
                    border.color: nameField.activeFocus ? deck.player.accent : "#3a3a44"
                    border.width: 1
                    color: "#121216"
                    radius: Math.round(deck.u * 0.15)
                }

                onAccepted: colorPopup.close()
            }
            Grid {
                columns: 4
                visible: colorPopup.hotCue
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
                visible: colorPopup.hotCue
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
        sequence: "M"
        onActivated: deck.setMemory()
    }
    Shortcut {
        enabled: deck.visible && deck.keysFree && deck.loaded
        sequence: "Q"
        onActivated: quantizeControl.value = quantizeControl.value > 0 ? 0 : 1
    }
    Shortcut {
        enabled: deck.visible && deck.keysFree && deck.loaded
        sequence: "Left"
        onActivated: deck.jumpBackward()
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
                sequences: [String(keyCue.index + 1), "Num+" + (keyCue.index + 1)]
                onActivated: {
                    keyHotcue.activate = 1;
                    keyHotcue.activate = 0;
                }
            }
        }
    }
}
