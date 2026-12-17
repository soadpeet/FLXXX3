import Mixxx 1.0 as Mixxx
import QtQuick
import "../" as Skin
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PREPARATION on the phone, DUAL: deck 1 and deck 2 side by side to try out a transition. The
// two moving waveforms touch each other (half waveforms), every deck has its own hot cues, beat
// jump, loop, SYNC, BASS, CUE and PLAY.
//
// The fader takes only mids and highs, every deck has its own switch for the bass.
//
// What is only for the test (tempo, SYNC, BASS, fader) is put back when DUAL is left; hot
// cues are stored like everywhere else.
Item {
    id: dual

    // PrepDeck (popups, jump size, choice of the deck).
    required property var prep
    // DUAL is in use (also while the library is open): the sound of both decks is set up for it.
    property bool active: false
    readonly property var player: prep.player
    // With a DJ mixer: its own crossfader and EQ.
    readonly property bool mixer: Mixxx.DeviceStatus.controllerConnected

    // Everything except the waveforms has a fixed height (in units) ...
    readonly property real fixedUnits: 29.8
    // ... bigger on a tall screen: the waveforms get at least a quarter of the height.
    readonly property real u: Math.min(prep.u * 1.25, height * 0.75 / fixedUnits)
    readonly property real f: Math.min(prep.f, u * 1.3)
    readonly property real gap: Math.round(u * 0.3)
    readonly property real rowH: Math.round(u * 2.35)
    readonly property bool bothLoaded: side1.loaded && side2.loaded

    // ---- the sound ----
    // The fader fades only mids and highs over (EQ of the decks, not the crossfader of the
    // engine): -1 only deck 1, 0 both in full, 1 only deck 2.
    property real fader: 0
    // The bass of each deck on / off (one, both or none).
    property bool bass1: true
    property bool bass2: false
    function toggleBass(deck) {
        if (deck === 1)
            dual.bass1 = !dual.bass1;
        else
            dual.bass2 = !dual.bass2;
    }
    // The cut of the EQ: to silence (ISO), also when -26 dB is chosen for the DJ mode.
    Mixxx.ControlProxy {
        id: eqMode

        group: "[AndroidDJ]"
        key: "eq_mode"

        onValueChanged: {
            if (dual.active && value !== 0)
                Qt.callLater(() => { if (dual.active) eqMode.value = 0; });
        }
    }
    property var before: null
    // Not before all controls are connected: what they were set to is put back later.
    property bool ready: false
    readonly property bool inUse: ready && active
    onInUseChanged: dual.inUse ? dual.enter() : dual.leave()
    Component.onCompleted: dual.ready = true
    function enter() {
        if (dual.before)
            return;
        dual.before = { eqMode: eqMode.value, sides: [side1.soundState(), side2.soundState()] };
        dual.fader = 0;
        // At first only the master has its bass.
        dual.bass1 = dual.masterDeck === 1;
        dual.bass2 = dual.masterDeck === 2;
        eqMode.value = 0;
        side1.setUp();
        side2.setUp();
        masterSoon.restart();
    }
    function leave() {
        if (!dual.before)
            return;
        const old = dual.before;
        dual.before = null;
        side1.putBack(old.sides[0]);
        side2.putBack(old.sides[1]);
        eqMode.value = old.eqMode;
        // Turning SYNC off on one deck can turn the other one on again (leader of the DJ mode).
        Qt.callLater(() => {
            if (dual.inUse)
                return;
            side1.putSyncBack(old.sides[0]);
            side2.putSyncBack(old.sides[1]);
        });
    }
    function pauseBoth() {
        side1.pause();
        side2.pause();
    }

    // ---- MASTER: the deck that keeps its own tempo, the other one follows (SYNC is always on) ----
    property int masterDeck: 1
    function setMaster(deck) {
        dual.masterDeck = deck;
        dual.applyMaster();
    }
    function applyMaster() {
        if (!dual.inUse)
            return;
        const chosen = dual.masterDeck === 1 ? side1 : side2;
        const other = dual.masterDeck === 1 ? side2 : side1;
        // Only one track so far: at its own tempo.
        if (chosen.loaded)
            chosen.lead();
        else if (other.loaded)
            other.lead();
    }
    // After loading: the engine first gives the new track the tempo of the other one.
    Timer {
        id: masterSoon

        interval: 200
        onTriggered: dual.applyMaster()
    }
    function alignSoon(side, delay) {
        alignBeats.side = side;
        alignBeats.interval = delay;
        alignBeats.restart();
    }
    // SYNC: the beats of the deck that was just started (or moved) on the beats of the other one, wherever
    // the waveforms were dragged to.
    Timer {
        id: alignBeats

        property var side: null

        onTriggered: {
            if (side && side1.playing && side2.playing && side1.synced && side2.synced)
                side.align();
        }
    }
    // Everything of one deck that is not drawn.
    component Side: Item {
        id: side

        required property string group
        required property int number
        readonly property bool hasBass: number === 1 ? dual.bass1 : dual.bass2
        onHasBassChanged: side.applyEq()
        readonly property real midHigh: Math.max(0, Math.min(1, number === 1 ? 1 - dual.fader : 1 + dual.fader))
        onMidHighChanged: side.applyEq()
        function applyEq() {
            if (!dual.inUse)
                return;
            killControl.value = side.hasBass ? 0 : 1;
            if (!dual.mixer) {
                midControl.value = side.midHigh;
                highControl.value = side.midHigh;
            }
        }
        // Held here: the object would otherwise be cleaned up, and the track with it.
        readonly property var deckPlayer: Mixxx.PlayerManager.getPlayer(group)
        readonly property var track: deckPlayer ? deckPlayer.currentTrack : null
        readonly property bool loaded: loadedControl.value > 0
        readonly property bool playing: playControl.value > 0
        readonly property real duration: durationControl.value
        readonly property real seconds: duration * positionControl.value
        readonly property real bpm: bpmControl.value
        // Analysed only after loading: its own tempo is known now.
        onOwnBpmChanged: if (dual.inUse) masterSoon.restart()
        // The BPM of the track itself (positions in the track do not depend on the tempo).
        readonly property real ownBpm: fileBpm.value
        // Seconds of the track in one second.
        readonly property real speed: ownBpm > 0 && bpm > 0 ? bpm / ownBpm : 1
        readonly property bool synced: syncControl.value > 0
        readonly property bool looping: loopEnabled.value > 0
        readonly property real loopBeats: loopSize.value
        readonly property int jumpBeats: dual.prep.jumpBeats
        readonly property real firstBeat: loaded && track ? track.firstBeatSeconds() : 0
        property string keyText: ""

        function readKey() {
            side.keyText = side.track ? dual.prep.keyOfTrack(side.track) : "";
        }
        onTrackChanged: {
            Qt.callLater(side.readKey);
        }
        onLoadedChanged: {
            Qt.callLater(side.readKey);
            if (dual.inUse && side.loaded)
                side.setUp();
            masterSoon.restart();
        }
        visible: false

        function soundState() {
            return { orientation: orientationControl.value, sync: syncControl.value, keylock: keylockControl.value,
                kill: killControl.value, mid: midControl.value, high: highControl.value, rate: rateControl.value };
        }
        function setUp() {
            if (!dual.mixer)
                orientationControl.value = 1;
            side.applyEq();
            keylockControl.value = 1;
            syncControl.value = 1;
        }
        function putSyncBack(old) {
            syncControl.value = old.sync;
            rateControl.value = old.rate;
        }
        function putBack(old) {
            side.pause();
            syncControl.value = old.sync;
            orientationControl.value = old.orientation;
            killControl.value = old.kill;
            if (!dual.mixer) {
                midControl.value = old.mid;
                highControl.value = old.high;
            }
            keylockControl.value = old.keylock;
            rateControl.value = old.rate;
        }
        function pause() {
            playControl.value = 0;
        }
        function play() {
            if (side.loaded)
                playControl.value = 1;
        }
        function togglePlay() {
            if (!side.loaded)
                return;
            playControl.value = side.playing ? 0 : 1;
            if (side.playing) {
                dual.alignSoon(side, 30);
            }
        }
        function align() {
            dual.prep.tap(phaseControl);
        }
        function cue(pressed) {
            cueControl.value = pressed ? 1 : 0;
        }
        function goTo(seconds) {
            if (side.duration > 0)
                positionControl.value = Math.max(0, Math.min(1, seconds / side.duration));
        }
        function lead() {
            leaderControl.value = 1;
            rateControl.value = 0;
        }
        function toggleLoop() {
            dual.prep.tap(side.looping ? reloopToggle : loopActivate);
        }
        function stepLoop(up) {
            if (side.looping)
                dual.prep.tap(up ? loopDouble : loopHalve);
            else
                loopSize.value = Math.max(1 / 32, Math.min(512, up ? loopSize.value * 2 : loopSize.value / 2));
        }
        // Like in the view of one deck: not behind the end, back only to the first beat.
        function jump(direction) {
            const length = side.ownBpm > 0 ? side.jumpBeats * 60 / side.ownBpm : 0;
            if (direction > 0) {
                if (length === 0 || side.seconds + length < side.duration)
                    dual.prep.tap(jumpForward);
            } else if (length === 0 || side.firstBeat < 0 || side.seconds - length >= side.firstBeat - 0.005) {
                dual.prep.tap(jumpBack);
            } else if (side.seconds > side.firstBeat + 0.005) {
                side.goTo(side.firstBeat);
            }
        }
        // Bar.beat from the first beat of the grid.
        readonly property string barText: {
            if (!side.loaded || side.ownBpm <= 0 || side.firstBeat < 0)
                return "";
            const beats = Math.floor((side.seconds - side.firstBeat) * side.ownBpm / 60 + 0.01);
            return beats < 0 ? "–" : (Math.floor(beats / 4) + 1) + "." + (beats % 4 + 1);
        }

        Mixxx.ControlProxy { id: loadedControl; group: side.group; key: "track_loaded" }
        Mixxx.ControlProxy { id: playControl; group: side.group; key: "play" }
        Mixxx.ControlProxy { id: cueControl; group: side.group; key: "cue_default" }
        Mixxx.ControlProxy {
            id: positionControl

            property real lastSeconds: 0

            group: side.group
            key: "playposition"

            // A jump while it plays (hot cue, overview): on the beat again.
            onValueChanged: {
                const now = value * side.duration;
                if (dual.inUse && side.playing && !side.looping && Math.abs(now - lastSeconds) > 0.5 && !alignBeats.running)
                    dual.alignSoon(side, 30);
                lastSeconds = now;
            }
        }
        Mixxx.ControlProxy { id: durationControl; group: side.group; key: "duration" }
        Mixxx.ControlProxy { id: bpmControl; group: side.group; key: "bpm" }
        Mixxx.ControlProxy { id: fileBpm; group: side.group; key: "file_bpm" }
        Mixxx.ControlProxy { id: rateControl; group: side.group; key: "rate" }
        Mixxx.ControlProxy {
            id: syncControl

            group: side.group
            key: "sync_enabled"

            // Always on here.
            onValueChanged: {
                if (dual.inUse && value <= 0)
                    Qt.callLater(side.setUp);
            }
        }
        Mixxx.ControlProxy { id: phaseControl; group: side.group; key: "beatsync_phase" }
        Mixxx.ControlProxy { id: leaderControl; group: side.group; key: "sync_leader" }
        Mixxx.ControlProxy { id: keylockControl; group: side.group; key: "keylock" }
        Mixxx.ControlProxy {
            id: orientationControl

            group: side.group
            key: "orientation"

            // The DJ mode sets its own value when it is built.
            onValueChanged: {
                if (dual.inUse && !dual.mixer && value !== 1)
                    Qt.callLater(side.setUp);
            }
        }
        Mixxx.ControlProxy { id: killControl; group: "[EqualizerRack1_" + side.group + "_Effect1]"; key: "button_parameter1" }
        Mixxx.ControlProxy { id: midControl; group: "[EqualizerRack1_" + side.group + "_Effect1]"; key: "parameter2" }
        Mixxx.ControlProxy { id: highControl; group: "[EqualizerRack1_" + side.group + "_Effect1]"; key: "parameter3" }
        Mixxx.ControlProxy { id: loopEnabled; group: side.group; key: "loop_enabled" }
        Mixxx.ControlProxy { id: loopSize; group: side.group; key: "beatloop_size" }
        Mixxx.ControlProxy { id: loopActivate; group: side.group; key: "beatloop_activate" }
        Mixxx.ControlProxy { id: loopDouble; group: side.group; key: "loop_double" }
        Mixxx.ControlProxy { id: loopHalve; group: side.group; key: "loop_halve" }
        Mixxx.ControlProxy { id: reloopToggle; group: side.group; key: "reloop_toggle" }
        Mixxx.ControlProxy { id: jumpBack; group: side.group; key: "beatjump_" + side.jumpBeats + "_backward" }
        Mixxx.ControlProxy { id: jumpForward; group: side.group; key: "beatjump_" + side.jumpBeats + "_forward" }
    }
    Side {
        id: side1

        group: "[Channel1]"
        number: 1
    }
    Side {
        id: side2

        group: "[Channel2]"
        number: 2
    }

    // One finger on this item. Unlike with a MouseArea, other fingers can press other buttons at
    // the same time (PLAY of both decks, BASS of both decks, the crossfader and a button ...).
    component Finger: MultiPointTouchArea {
        id: finger

        property bool pressed: false
        property bool wasHeld: false
        signal down(real x, real y)
        signal moved(real x, real y)
        // up: always at the end; tapped: let go on the item, and not after held.
        signal up
        signal tapped
        signal held

        function finish() {
            if (!finger.pressed)
                return;
            finger.pressed = false;
            holdTimer.stop();
            finger.up();
        }

        anchors.fill: parent
        maximumTouchPoints: 1
        minimumTouchPoints: 1
        onCanceled: finger.finish()
        onEnabledChanged: if (!enabled) finger.finish()
        onPressed: points => {
            finger.pressed = true;
            finger.wasHeld = false;
            holdTimer.restart();
            finger.down(points[0].x, points[0].y);
        }
        onReleased: points => {
            const inside = points[0].x >= 0 && points[0].y >= 0 && points[0].x <= width && points[0].y <= height;
            const tap = finger.pressed && inside && !finger.wasHeld;
            finger.finish();
            if (tap)
                finger.tapped();
        }
        onUpdated: points => {
            if (points.length > 0)
                finger.moved(points[0].x, points[0].y);
        }

        Timer {
            id: holdTimer

            interval: 600
            onTriggered: {
                finger.wasHeld = true;
                finger.held();
            }
        }
    }
    component DualButton: Rectangle {
        id: button

        property string text: ""
        property string subText: ""
        property bool lit: false
        property bool usable: true
        property color litColor: dual.player.accent
        property real textSize: 0.66
        signal pressed
        signal tapped

        border.color: lit ? litColor : "#3a3a44"
        border.width: 1
        color: buttonArea.pressed ? "#3a3a46" : (lit ? Qt.rgba(litColor.r, litColor.g, litColor.b, 0.24) : "#26262d")
        height: dual.rowH
        opacity: usable ? 1 : 0.4
        radius: Math.round(dual.u * 0.3)

        Column {
            anchors.centerIn: parent
            width: parent.width - 4

            Text {
                color: button.lit ? "#ffffff" : "#d4d4dc"
                elide: Text.ElideRight
                font.pixelSize: Math.round(dual.f * button.textSize)
                font.weight: Font.Medium
                horizontalAlignment: Text.AlignHCenter
                text: button.text
                width: parent.width
            }
            Text {
                color: "#c8c8d0"
                elide: Text.ElideRight
                font.pixelSize: Math.round(dual.f * 0.5)
                horizontalAlignment: Text.AlignHCenter
                text: button.subText
                visible: text !== ""
                width: parent.width
            }
        }
        Finger {
            id: buttonArea

            enabled: button.usable
            onDown: button.pressed()
            onTapped: button.tapped()
        }
    }
    // A hot cue: a tap sets / jumps, a long press opens colour, name and DELETE.
    component Pad: Rectangle {
        id: pad

        required property var side
        required property int index

        border.color: "#33333b"
        border.width: 1
        color: padArea.pressed ? "#3a3a46" : "#26262d"
        height: dual.rowH
        opacity: pad.side.loaded ? 1 : 0.4
        radius: Math.round(dual.u * 0.3)

        Skin.Hotcue {
            id: cue

            group: pad.side.group
            hotcueNumber: pad.index + 1
        }
        Rectangle {
            anchors.centerIn: parent
            color: cue.isSet ? cue.color : "transparent"
            height: Math.round(Math.min(pad.height * 0.62, pad.width * 0.6))
            radius: Math.round(dual.u * 0.15)
            width: Math.round(height * 1.15)

            Text {
                anchors.centerIn: parent
                color: cue.isSet ? "#111111" : "#8a8a96"
                font.pixelSize: Math.round(parent.height * 0.7)
                font.weight: Font.DemiBold
                text: String.fromCharCode(65 + pad.index)
            }
        }
        // A cue was just set here: its colour can be chosen at once.
        property bool askColour: false
        Connections {
            function onIsSetChanged() {
                if (!pad.askColour)
                    return;
                pad.askColour = false;
                if (cue.isSet)
                    Qt.callLater(() => dual.prep.openCue(pad.side.group, pad, pad.index));
            }

            target: cue
        }
        Finger {
            id: padArea

            // While it plays the jump comes with the touch (see CueCell in PrepDeck); a long
            // press goes back to where the track was.
            property bool jumped: false
            property real beforeSeconds: 0
            property real beforeTime: 0

            enabled: pad.side.loaded
            onDown: {
                padArea.jumped = cue.isSet && pad.side.playing;
                if (!padArea.jumped)
                    return;
                padArea.beforeSeconds = pad.side.seconds;
                padArea.beforeTime = Date.now();
                cue.activate = 1;
                cue.activate = 0;
            }
            onTapped: {
                if (padArea.jumped)
                    return;
                pad.askColour = !cue.isSet;
                cue.activate = 1;
                cue.activate = 0;
            }
            onHeld: {
                if (padArea.jumped)
                    pad.side.goTo(padArea.beforeSeconds + (Date.now() - padArea.beforeTime) / 1000 * pad.side.speed);
                if (cue.isSet)
                    dual.prep.openCue(pad.side.group, pad, pad.index);
            }
        }
    }
    // Title, artist, BPM and key of a deck (a tap: choose a track for it) and the whole track.
    component Head: Column {
        id: head

        required property var side
        required property string number

        spacing: Math.round(dual.u * 0.8)

        Rectangle {
            color: headArea.pressed ? "#26262d" : "#16161b"
            height: Math.round(dual.u * 4.6)
            radius: Math.round(dual.u * 0.3)
            width: head.width

            Text {
                id: numberText

                color: dual.player.accent
                font.pixelSize: Math.round(dual.f * 1.2)
                font.weight: Font.Bold
                text: head.number
                x: Math.round(dual.u * 0.4)
                y: Math.round(dual.u * 0.3)
            }
            Column {
                anchors.left: parent.left
                anchors.leftMargin: Math.round(dual.u * 2.4)
                anchors.right: parent.right
                anchors.rightMargin: Math.round(dual.u * 0.3)
                anchors.verticalCenter: parent.verticalCenter

                Text {
                    color: head.side.loaded ? "#ffffff" : "#8a8a96"
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(dual.f * 0.82)
                    font.weight: Font.DemiBold
                    text: head.side.loaded && head.side.track ? (head.side.track.title || "?") : "tap: choose a track"
                    width: parent.width
                }
                Text {
                    color: "#a6a6b0"
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(dual.f * 0.66)
                    text: head.side.loaded && head.side.track ? (head.side.track.artist || " ") : " "
                    width: parent.width
                }
                Text {
                    color: "#ececf1"
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(dual.f * 0.72)
                    text: head.side.loaded ? (head.side.bpm > 0 ? head.side.bpm.toFixed(2) : "–") + (head.side.keyText !== "" ? "  ·  " + head.side.keyText : "") : " "
                    width: parent.width
                }
            }
            MouseArea {
                id: headArea

                anchors.fill: parent
                onClicked: {
                    dual.prep.chooseDeck(head.side.group);
                    dual.prep.libraryRequested();
                }
            }
            DJ.PlaylistButton {
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Math.round(dual.u * 0.35)
                group: head.side.group
                height: Math.round(dual.u * 1.6)
                prep: dual.prep
                x: Math.round(dual.u * 0.35)
            }
        }
        Skin.WaveformOverview {
            alwaysInteractive: true
            backgroundColor: "#000000"
            group: head.side.group
            height: Math.round(dual.u * 2.4)
            width: head.width
        }
    }
    component WaveInfo: Text {
        property bool atTop: true

        color: "#ececf1"
        font.family: "monospace"
        font.pixelSize: Math.round(dual.f * 0.66)
        style: Text.Outline
        styleColor: "#000000"
        y: atTop ? Math.round(dual.u * 0.2) : parent.height - height - Math.round(dual.u * 0.2)
    }
    component Wave: Rectangle {
        id: wave

        required property var side
        property int half: 1

        clip: true
        color: "#000000"
        height: lanes.laneHeight
        width: lanes.width

        Skin.WaveformDisplay {
            id: waveDisplay

            anchors.fill: parent
            group: wave.side.group
            half: wave.half
            mouseScrub: true
            // Dragged while both play: on the beat again when it has come to rest.
            onScrubEnded: dual.alignSoon(wave.side, 300)
            // One zoom for both, or the beats would not be below each other.
            zoomGroupOverride: "[Channel1]"
            zoomScale: dual.player.height > dual.player.width ? dual.player.height / dual.player.width : 1
            visible: wave.side.loaded
        }
        property bool notAnalysed: false
        readonly property bool waveLoaded: wave.side.loaded
        onWaveLoadedChanged: wave.notAnalysed = false
        Timer {
            interval: 1500
            repeat: true
            running: !Mixxx.Analysis.allowed && wave.waveLoaded && wave.visible
            onTriggered: wave.notAnalysed = Mixxx.Analysis.deckMissing(wave.side.group)
        }
        Text {
            anchors.centerIn: parent
            color: "#ff9a3c"
            font.pixelSize: Math.round(dual.f * 0.7)
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            style: Text.Outline
            styleColor: "#000000"
            text: "NOT ANALYSED\nanalyse it on the PC, then sync"
            visible: wave.notAnalysed && !Mixxx.Analysis.allowed && wave.waveLoaded
        }
        WaveInfo {
            atTop: wave.half === 1
            text: wave.side.loaded ? "-" + dual.prep.timeText((wave.side.duration - wave.side.seconds)) : ""
            x: Math.round(dual.u * 0.3)
        }
        WaveInfo {
            atTop: wave.half === 1
            color: "#5aa8ff"
            text: wave.side.barText
            x: wave.width - width - Math.round(dual.u * 0.3)
        }
    }
    component Buttons: Column {
        id: buttons

        required property var side
        readonly property real third: (width - 2 * spacing) / 3
        readonly property real quarter: (width - 3 * spacing) / 4

        spacing: dual.gap

        Grid {
            columns: 4
            spacing: buttons.spacing

            Repeater {
                model: 8

                Pad {
                    side: buttons.side
                    width: buttons.quarter
                }
            }
        }
        Row {
            spacing: buttons.spacing

            DualButton {
                text: "‹"
                textSize: 1
                usable: buttons.side.loaded
                width: buttons.quarter
                onPressed: buttons.side.jump(-1)
            }
            DualButton {
                id: jumpButton

                text: dual.prep.jumpText
                width: buttons.quarter * 2 + buttons.spacing
                onTapped: dual.prep.openJump(jumpButton)
            }
            DualButton {
                text: "›"
                textSize: 1
                usable: buttons.side.loaded
                width: buttons.quarter
                onPressed: buttons.side.jump(1)
            }
        }
        Row {
            spacing: buttons.spacing

            DualButton {
                text: "½"
                usable: buttons.side.loaded
                width: buttons.quarter
                onPressed: buttons.side.stepLoop(false)
            }
            DualButton {
                lit: buttons.side.looping
                litColor: "#3ddc84"
                text: "LOOP " + dual.prep.sizeText(buttons.side.loopBeats)
                usable: buttons.side.loaded
                width: buttons.quarter * 2 + buttons.spacing
                onPressed: buttons.side.toggleLoop()
            }
            DualButton {
                text: "×2"
                usable: buttons.side.loaded
                width: buttons.quarter
                onPressed: buttons.side.stepLoop(true)
            }
        }
        // Here is the fader (faderArea), over both decks.
        Item {
            height: faderArea.height
            visible: !dual.mixer
            width: 1
        }
        // BASS at the outer edge; between the two: the MASTER switch.
        Item {
            height: dual.rowH
            width: buttons.width

            DualButton {
                lit: buttons.side.hasBass
                text: "BASS"
                width: Math.round(buttons.width - dual.switchWidth / 2)
                x: buttons.side === side1 ? 0 : buttons.width - width
                onPressed: dual.toggleBass(buttons.side.number)
            }
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: Math.round(dual.u * 1.2)

            Rectangle {
                border.color: cueArea.pressed ? dual.player.accent : "#8a8a96"
                border.width: 2
                color: "transparent"
                height: Math.round(dual.u * 4.2)
                opacity: buttons.side.loaded ? 1 : 0.4
                radius: height / 2
                width: height

                Text {
                    anchors.centerIn: parent
                    color: dual.player.accent
                    font.pixelSize: Math.round(dual.f * 0.95)
                    font.weight: Font.DemiBold
                    text: "CUE"
                }
                Finger {
                    id: cueArea

                    enabled: buttons.side.loaded
                    onDown: buttons.side.cue(true)
                    onUp: buttons.side.cue(false)
                }
            }
            Rectangle {
                color: playArea.pressed ? Qt.darker(dual.player.accent, 1.2) : dual.player.accent
                height: Math.round(dual.u * 4.2)
                opacity: buttons.side.loaded ? 1 : 0.4
                radius: height / 2
                width: height

                DJ.PlayerIcon {
                    anchors.centerIn: parent
                    color: "#111111"
                    height: Math.round(parent.height * 0.42)
                    name: buttons.side.playing ? "pause" : "play"
                    width: height
                }
                Finger {
                    id: playArea

                    enabled: buttons.side.loaded
                    onDown: buttons.side.togglePlay()
                }
            }
        }
    }

    // ---- from the top ----
    readonly property real edge: Math.round(u * 0.4)
    readonly property real halfWidth: Math.floor((width - 3 * edge) / 2)

    Row {
        id: heads

        spacing: dual.edge
        x: dual.edge

        Head {
            number: "1"
            side: side1
            width: dual.halfWidth
        }
        Head {
            number: "2"
            side: side2
            width: dual.halfWidth
        }
    }
    Column {
        id: lanes

        readonly property real laneHeight: Math.max(Math.round(dual.u * 2), Math.floor((buttonRow.y - 2 * dual.gap - y - 2) / 2))

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: heads.bottom
        anchors.topMargin: dual.gap
        spacing: 2

        Wave {
            id: wave1

            half: 1
            side: side1
        }
        Wave {
            id: wave2

            half: 2
            side: side2
        }
    }
    // QUANTIZE (one switch for both decks), where the two waveforms touch.
    DJ.QuantizeBadge {
        accent: dual.player.accent
        anchors.right: parent.right
        anchors.rightMargin: Math.round(dual.u * 0.4)
        beat: dual.prep.quantizeBeat
        on: dual.prep.quantized
        size: Math.round(dual.u * 1.8)
        y: Math.round(lanes.y + lanes.laneHeight + 1 - height / 2)
        onToggled: dual.prep.setQuantize(dual.prep.quantized ? 0 : 1)
    }
    Row {
        id: buttonRow

        anchors.bottom: parent.bottom
        anchors.bottomMargin: dual.gap * 2
        spacing: dual.edge
        x: dual.edge

        Buttons {
            side: side1
            width: dual.halfWidth
        }
        Buttons {
            side: side2
            width: dual.halfWidth
        }
    }
    // Which deck is the MASTER: the switch points to it.
    readonly property real switchWidth: Math.round(u * 9)
    Item {
        id: masterSwitch

        height: dual.rowH
        width: dual.switchWidth
        x: Math.round((dual.width - width) / 2)
        // The BASS row: above CUE and PLAY, the last row of the buttons.
        y: buttonRow.y + buttonRow.height - Math.round(dual.u * 4.2) - dual.gap - height

        Text {
            id: masterText

            anchors.horizontalCenter: parent.horizontalCenter
            color: "#a6a6b0"
            font.letterSpacing: 1
            font.pixelSize: Math.round(dual.f * 0.5)
            text: "MASTER"
        }
        Repeater {
            model: 2

            Text {
                required property int index
                readonly property bool on: dual.masterDeck === index + 1

                anchors.verticalCenter: track.verticalCenter
                color: on ? dual.player.accent : "#8a8a96"
                font.pixelSize: Math.round(dual.f * 0.9)
                font.weight: Font.Bold
                text: String(index + 1)
                x: index === 0 ? track.x - width - dual.u * 0.5 : track.x + track.width + dual.u * 0.5
            }
        }
        Rectangle {
            id: track

            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            border.color: dual.player.accent
            border.width: 1
            color: Qt.rgba(dual.player.accent.r, dual.player.accent.g, dual.player.accent.b, 0.24)
            height: Math.round(dual.u * 1.5)
            radius: height / 2
            width: Math.round(height * 2)

            Rectangle {
                color: dual.player.accent
                height: parent.height - 4
                radius: height / 2
                width: height
                x: dual.masterDeck === 1 ? 2 : parent.width - width - 2
                y: 2

                Behavior on x {
                    NumberAnimation {
                        duration: 120
                    }
                }
            }
        }
        // A tap changes over.
        Finger {
            onDown: dual.setMaster(dual.masterDeck === 1 ? 2 : 1)
        }
    }
    // The fader for mids and highs (a double tap: to the middle). With a DJ mixer: the one of
    // the mixer.
    Item {
        id: faderArea

        height: Math.round(dual.u * 3)
        visible: !dual.mixer
        width: dual.width - 2 * dual.edge
        x: dual.edge
        y: masterSwitch.y - dual.gap - height

        Rectangle {
            id: faderLine

            anchors.centerIn: parent
            color: "#4a4a56"
            height: Math.round(dual.u * 0.25)
            radius: height / 2
            width: parent.width * 0.72
        }
        Rectangle {
            color: "#8a8a96"
            height: Math.round(dual.u * 0.9)
            width: 2
            x: Math.round(parent.width / 2) - 1
            y: Math.round((parent.height - height) / 2)
        }
        Repeater {
            model: ["1", "2"]

            Text {
                required property int index
                required property string modelData

                anchors.verticalCenter: parent.verticalCenter
                color: "#8a8a96"
                font.pixelSize: Math.round(dual.f * 0.9)
                font.weight: Font.DemiBold
                text: modelData
                x: index === 0 ? faderLine.x - width - dual.u * 1.6 : faderLine.x + faderLine.width + dual.u * 1.6
            }
        }
        Rectangle {
            id: faderKnob

            anchors.verticalCenter: parent.verticalCenter
            color: faderDrag.pressed ? "#ffffff" : "#d4d4dc"
            height: Math.round(dual.u * 2.6)
            radius: Math.round(dual.u * 0.25)
            width: Math.round(dual.u * 1.7)
            x: faderLine.x + faderLine.width * (dual.fader + 1) / 2 - width / 2

            Rectangle {
                anchors.centerIn: parent
                color: "#111111"
                height: parent.height
                width: 2
            }
        }
        Finger {
            id: faderDrag

            // Where the finger took the knob (a tap beside it moves it there).
            property real grab: 0
            property real startX: 0
            // The last touch was a short tap: the next one soon after it is a double tap.
            property real tapTime: 0
            property real downTime: 0
            property bool dragged: false
            // A double tap: in the middle until the finger is lifted.
            property bool centred: false

            function moveTo(x) {
                const value = (x - grab - faderLine.x) / faderLine.width * 2 - 1;
                // Catches in the middle.
                dual.fader = Math.abs(value) < 0.03 ? 0 : Math.max(-1, Math.min(1, value));
            }

            onDown: x => {
                downTime = Date.now();
                startX = x;
                dragged = false;
                centred = downTime - tapTime < 400;
                tapTime = 0;
                if (centred) {
                    dual.fader = 0;
                    return;
                }
                const middle = faderKnob.x + faderKnob.width / 2;
                grab = Math.abs(x - middle) < faderKnob.width ? x - middle : 0;
                moveTo(x);
            }
            onMoved: x => {
                if (Math.abs(x - startX) > dual.u * 0.8)
                    dragged = true;
                if (!centred && (dragged || grab === 0))
                    moveTo(x);
            }
            onUp: {
                if (!dragged && !centred && Date.now() - downTime < 350)
                    tapTime = Date.now();
            }
        }
    }
}
