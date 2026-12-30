import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls
import "../" as Skin
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PREPARATION mode (phone with both decks: PrepDual.qml): one deck (deck 1) above the library to prepare tracks: the moving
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
    // (Phone: always one deck, there is no room for two.)
    property bool twoDecks: Qt.platform.os !== "android" && Mixxx.Config.androidSetting("prep_two_decks", "0") === "1"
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
    // Phone (portrait, touch): header in two lines, the buttons in tabs, long press on a pad.
    readonly property bool phone: !player.desktop
    // Phone: the deck fills the screen (the waveform takes the free room).
    property bool fill: false
    // Phone: deck 1, DUAL (both side by side, PrepDual) or deck 2, chosen at the top.
    property bool dual: !player.desktop && Mixxx.Config.androidSetting("prep_phone_dual", "0") === "1"
    // The sound of DUAL stays while the library is open.
    readonly property bool dualActive: phone && dual && player.prep && player.active
    // The view of one deck is on the screen.
    readonly property bool singleShown: !collapsed && !dual
    function showView(view) {
        const dualView = view === "dual";
        if (!dualView)
            deck.chooseDeck(view);
        if (deck.dual === dualView) {
            // 1 <-> 2: only the deck on the screen may play.
            if (!dualView)
                (view === "[Channel1]" ? hiddenPlay2 : hiddenPlay1).value = 0;
            return;
        }
        deck.dual = dualView;
        Mixxx.Config.setAndroidSetting("prep_phone_dual", dualView ? "1" : "0");
    }
    function pauseBoth() {
        hiddenPlay1.value = 0;
        hiddenPlay2.value = 0;
    }
    readonly property bool anyPlaying: hiddenPlay1.value > 0 || hiddenPlay2.value > 0
    // DUAL: the popups of this view.
    function openCue(group, item, index) {
        deck.chooseDeck(group);
        colorPopup.openFor(item, index);
    }
    function openJump(item) {
        jumpPopup.openFor(item);
    }
    // Phone: room for the navigation bar of the system at the bottom.
    property real bottomInset: 0
    signal libraryRequested
    signal deckRequested
    // Phone with the list open: the deck is folded to one bar.
    property bool collapsed: false
    readonly property bool popupOpened: colorPopup.opened || bpmPopup.opened || jumpPopup.opened || playlistSheet.opened
    function closePopup() {
        colorPopup.close();
        bpmPopup.close();
        jumpPopup.close();
        playlistSheet.close();
    }
    // Height of a moving waveform when the deck fills the screen.
    readonly property real fillLaneHeight: phone
            ? Math.max(Math.round(u * 4),
                    height - titleGap - viewBar.height - header.height - overviewRow.height - phoneTime.height - phonePanel.height
                    - phoneBar.height - phoneTabBar.height - bottomInset - Math.round(u * 0.6))
            : Math.round(u * 4)
    // Phone: the buttons in two pages (cues and loops / beat grid).
    property string phonePage: "cues"
    // Half of the free room goes to the waveform, the other half makes the buttons bigger and
    // spreads them (17 u: height of the cues page at scale 1).
    // Between the title and the overview waveform.
    readonly property real titleGap: Math.round(u * 0.9)
    readonly property real phoneFree: height - titleGap - viewBar.height - header.height - overviewRow.height - phoneTime.height
            - phoneBar.height - phoneTabBar.height - bottomInset - Math.round(u * 0.6) - u * 17
    readonly property real pscale: phone ? Math.max(1, Math.min(1.9, 1 + phoneFree * 0.5 / (u * 17))) : 1
    readonly property real rowH: Math.round(u * 2.4 * pscale)
    readonly property real u: player.u
    readonly property real f: player.f
    readonly property var track: deckPlayer ? deckPlayer.currentTrack : null
    readonly property var deckPlayer: Mixxx.PlayerManager.getPlayer(group)
    readonly property bool loaded: trackLoaded.value > 0
    // Keys work while nothing else (a menu, a dialog) is open.
    property bool keysEnabled: true
    readonly property bool keysFree: keysEnabled && !deck.popupOpened

    function timeText(s) {
        // (A cue on the first beat can lie a few milliseconds before the track: 0:00.)
        if (!(s > -0.5))
            return "-:--";
        s = Math.max(0, s);
        const m = Math.floor(s / 60);
        const sec = Math.floor(s % 60);
        return m + ":" + (sec < 10 ? "0" : "") + sec;
    }
    // How far the jump buttons go: 1, 2, 4 or 8 bars (both decks, kept). The controls with a
    // fixed size, so that the jump size of the DJ view and of controllers stays.
    property int jumpBars: {
        const bars = Number(Mixxx.Config.androidSetting("prep_jump_bars", "1"));
        return [1, 2, 4, 8].indexOf(bars) >= 0 ? bars : 1;
    }
    readonly property int jumpBeats: jumpBars * 4
    readonly property string jumpText: jumpBars + (jumpBars === 1 ? " BAR" : " BARS")
    function setJumpBars(bars) {
        deck.jumpBars = bars;
        Mixxx.Config.setAndroidSetting("prep_jump_bars", String(bars));
    }
    // Beat jump forward, but not behind the end of the track.
    function jumpForwards() {
        if (bpmControl.value > 0 && durationControl.value > 0
                && deck.elapsed + deck.jumpBeats * 60 / bpmControl.value >= durationControl.value)
            return;
        deck.tap(jumpForward);
    }
    // Beat jump back, but not in front of the first beat of the track (there it stops).
    function jumpBackward() {
        const first = deck.track ? deck.track.firstBeatSeconds() : -1;
        if (first < 0 || !(bpmControl.value > 0) || !(durationControl.value > 0)) {
            deck.tap(jumpBack);
            return;
        }
        const target = deck.elapsed - deck.jumpBeats * 60 / bpmControl.value;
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
    Mixxx.ControlProxy { id: jumpBack; group: deck.group; key: "beatjump_" + deck.jumpBeats + "_backward" }
    Mixxx.ControlProxy { id: jumpForward; group: deck.group; key: "beatjump_" + deck.jumpBeats + "_forward" }
    Mixxx.ControlProxy { id: gridEarlier; group: deck.group; key: "beats_translate_earlier" }
    Mixxx.ControlProxy { id: gridLater; group: deck.group; key: "beats_translate_later" }
    Mixxx.ControlProxy { id: gridHere; group: deck.group; key: "beats_translate_curpos" }
    Mixxx.ControlProxy { id: bpmSet; group: deck.group; key: "beats_set_bpm" }
    Mixxx.ControlProxy { id: bpmHalve; group: deck.group; key: "beats_set_halve" }
    Mixxx.ControlProxy { id: bpmDouble; group: deck.group; key: "beats_set_double" }
    Mixxx.ControlProxy { id: gridUndo; group: deck.group; key: "beats_undo_adjustment" }
    Mixxx.ControlProxy { id: quantizeControl; group: deck.group; key: "quantize" }
    // One switch for deck 1 and deck 2 (each deck keeps its own one in the DJ view: hot cues
    // were not quantized when the other deck was chosen).
    Mixxx.ControlProxy { id: quantizeBoth1; group: "[Channel1]"; key: "quantize" }
    Mixxx.ControlProxy { id: quantizeBoth2; group: "[Channel2]"; key: "quantize" }
    function setQuantize(on) {
        quantizeBoth1.value = on;
        quantizeBoth2.value = on;
    }
    function alignQuantize() {
        if (deck.player.prep && (quantizeBoth1.value > 0) !== (quantizeBoth2.value > 0))
            deck.setQuantize(1);
    }
    Component.onCompleted: deck.alignQuantize()
    onVisibleChanged: deck.alignQuantize()
    readonly property bool quantized: quantizeControl.value > 0
    // The QUANTIZE BEAT VALUE (UTILITY).
    readonly property string quantizeBeat: deck.player.host ? String(deck.player.host.quantizeBeat || "1") : "1"
    Mixxx.ControlProxy { id: bpmTap; group: deck.group; key: "bpm_tap" }
    Mixxx.ControlProxy { id: bpmFaster; group: deck.group; key: "beats_adjust_faster" }
    Mixxx.ControlProxy { id: bpmSlower; group: deck.group; key: "beats_adjust_slower" }
    Mixxx.ControlProxy { id: loopSize; group: deck.group; key: "beatloop_size" }
    Mixxx.ControlProxy { id: loopActivate; group: deck.group; key: "beatloop_activate" }
    Mixxx.ControlProxy { id: loopDouble; group: deck.group; key: "loop_double" }
    Mixxx.ControlProxy { id: loopHalve; group: deck.group; key: "loop_halve" }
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
        if (y >= pcDecks.y)
            return x < width / 2 ? "[Channel1]" : "[Channel2]";
        return y < lanes.y + lanes.children[0].height + 1 ? "[Channel1]" : "[Channel2]";
    }

    implicitHeight: pcDecks.y + pcDecks.height + Math.round(u * 0.6)
    readonly property real elapsed: durationControl.value * positionControl.value

    // ---- cues of the deck (hot cues 0-7 on the pads, memory cues from index 16) ----
    readonly property int firstMemory: 16
    readonly property int memorySlots: 20
    readonly property color memoryColor: "#e03030"
    property var cues: []
    readonly property var memoryCues: cues.filter(c => c.index >= firstMemory)
    // 2 DECKS: those of the deck that is not chosen (its pads are there too).
    readonly property var otherTrack: twoDecks ? trackOf(group === "[Channel2]" ? "[Channel1]" : "[Channel2]") : null
    property var otherCues: []
    function refreshCues() {
        deck.cues = deck.track && deck.loaded ? deck.track.cueList() : [];
        deck.otherCues = deck.otherTrack ? deck.otherTrack.cueList() : [];
    }
    onOtherTrackChanged: Qt.callLater(deck.refreshCues)
    Connections {
        function onCuesChanged() {
            Qt.callLater(deck.refreshCues);
        }

        ignoreUnknownSignals: true
        target: deck.otherTrack
    }
    function cueOf(index, other) {
        for (const c of other ? deck.otherCues : deck.cues) {
            if (c.index === index)
                return c;
        }
        return null;
    }
    // ---- the track of a deck into a playlist (phone: +) ----
    readonly property var player1: Mixxx.PlayerManager.getPlayer("[Channel1]")
    readonly property var player2: Mixxx.PlayerManager.getPlayer("[Channel2]")
    function trackOf(group) {
        const p = group === "[Channel2]" ? deck.player2 : deck.player1;
        return p && deck.loadedOf(group) ? p.currentTrack : null;
    }
    // Its id for the rekordbox playlists, "" if it cannot go into them.
    function playlistIdOf(group) {
        const track = deck.trackOf(group);
        if (!track || !deck.phone || !Mixxx.PcSync.playlistsEditable)
            return "";
        const entry = deck.entryOfTrack(track);
        const id = entry ? deck.player.rekordboxIdOf(entry.info) : "";
        return id !== "" ? id : Mixxx.PcSync.trackIdForUrl(String(track.trackLocationUrl || ""));
    }
    function openPlaylists(group) {
        const track = deck.trackOf(group);
        playlistSheet.openFor(deck.playlistIdOf(group), track ? track.title : "");
    }
    function addToLastPlaylist(group) {
        const list = deck.player.lastPlaylist();
        const id = deck.playlistIdOf(group);
        if (!list || id === "") {
            deck.openPlaylists(group);
            return;
        }
        if (Mixxx.PcSync.playlistsOfTrack(id).indexOf(list.id) >= 0)
            message.show("Already in " + list.name);
        else if (Mixxx.PcSync.addToPlaylist(list.id, id))
            message.show("Added to " + list.name);
    }
    // ---- the order of the hot cues ----
    function moveHotCue(from, to) {
        if (!deck.track || from === to)
            return;
        deck.track.moveHotCue(from, to);
        Qt.callLater(deck.refreshCues);
    }
    function sortHotCues() {
        if (!deck.track)
            return;
        deck.track.sortHotCues();
        Qt.callLater(deck.refreshCues);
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
    // Phone over the whole screen: also under the navigation bar of the system (the list
    // behind may not show through there).
    Rectangle {
        color: "#0c0c10"
        height: deck.fill ? deck.u * 8 : 0
        visible: deck.fill
        width: parent.width
        y: parent.height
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
            zoomScale: deck.phone && deck.player.height > deck.player.width ? deck.player.height / deck.player.width : 1
            visible: lane.laneLoaded

            onScrubStarted: deck.chooseDeck(lane.laneGroup)
        }
        // Phone: nothing is analysed here while it is paired with a computer.
        property bool notAnalysed: false

        onLaneLoadedChanged: lane.notAnalysed = false

        Timer {
            interval: 1500
            repeat: true
            running: !Mixxx.Analysis.allowed && lane.laneLoaded && lane.visible
            onTriggered: lane.notAnalysed = Mixxx.Analysis.deckMissing(lane.laneGroup)
        }
        Text {
            anchors.centerIn: parent
            color: "#ff9a3c"
            font.pixelSize: Math.round(deck.f * 0.7)
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            style: Text.Outline
            styleColor: "#000000"
            text: "NOT ANALYSED\nanalyse it on the PC, then sync"
            visible: lane.notAnalysed && !Mixxx.Analysis.allowed && lane.laneLoaded
        }
        Text {
            anchors.centerIn: parent
            color: "#6e6e78"
            font.pixelSize: Math.round(deck.f * 0.7)
            text: deck.twoDecks ? "DECK " + (lane.laneGroup === "[Channel1]" ? "1" : "2") + "  ·  drag a track here"
                                : "PREPARATION  ·  click a track or drag it here"
            visible: !lane.laneLoaded && !deck.phone
        }
        DJ.QuantizeBadge {
            accent: deck.player.accent
            anchors.bottom: parent.bottom
            anchors.margins: Math.round(deck.u * 0.4)
            anchors.right: parent.right
            beat: deck.quantizeBeat
            on: deck.quantized
            size: Math.round(deck.u * 1.8)
            // (Computer: with the tools at the top right.)
            visible: deck.phone
            onToggled: deck.setQuantize(deck.quantized ? 0 : 1)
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
        readonly property var cueInfo: cue.isSet ? deck.cueOf(index, !ownDeck) : null
        readonly property string name: cueInfo ? (cueInfo.label || (cueInfo.end >= 0 ? "LOOP" : "")) : ""

        // ---- computer: dragged onto another pad of the deck the two change places ----
        property bool dragging: false
        // The pad under the mouse, null elsewhere.
        property var dropCell: null
        property bool dropHere: false
        property point dragFrom: Qt.point(0, 0)
        // Where the track was when the pad was pressed (a press already jumps to the cue).
        property real beforePosition: 0
        property real beforeTime: 0
        property bool beforePlaying: false
        readonly property color cueColor: cue.color

        function cellAt(x, y) {
            for (const other of cell.parent.children) {
                if (other.cellGroup !== cell.cellGroup)
                    continue;
                const p = cell.mapToItem(other, x, y);
                if (p.x >= 0 && p.y >= 0 && p.x < other.width && p.y < other.height)
                    return other;
            }
            return null;
        }
        function dragStart(x, y) {
            cell.dragFrom = Qt.point(x, y);
            cell.beforePosition = positionControl.value;
            cell.beforeTime = Date.now();
            cell.beforePlaying = playControl.value > 0;
        }
        // jumped: the press had started the cue; that is taken back.
        function dragMove(x, y, jumped) {
            if (!cell.dragging) {
                if (!cue.isSet || Math.abs(x - cell.dragFrom.x) + Math.abs(y - cell.dragFrom.y) < deck.u * 0.6)
                    return;
                cell.dragging = true;
                if (jumped) {
                    cue.activate = 0;
                    backTimer.restart();
                }
            }
            const target = cell.cellAt(x, y);
            if (target !== cell.dropCell) {
                if (cell.dropCell)
                    cell.dropCell.dropHere = false;
                cell.dropCell = target;
                if (target && target !== cell)
                    target.dropHere = true;
            }
            dragLabel.x = x - dragLabel.width / 2;
            dragLabel.y = y - dragLabel.height / 2;
        }
        // True: it was a drag (no click).
        function dragEnd(drop) {
            if (!cell.dragging)
                return false;
            const target = cell.dropCell;
            cell.dragging = false;
            cell.dropCell = null;
            if (target)
                target.dropHere = false;
            if (drop && target && target !== cell)
                deck.moveHotCue(cell.index, target.index);
            return true;
        }
        Timer {
            id: backTimer

            interval: 50
            onTriggered: cell.jumpBack()
        }
        function jumpBack() {
            const passed = cell.beforePlaying && durationControl.value > 0 ? (Date.now() - cell.beforeTime) / 1000 / durationControl.value : 0;
            positionControl.value = cell.beforePosition + passed;
        }
        z: dragging ? 5 : 0

        readonly property bool hovered: !deck.phone && (cellArea.containsMouse || colorArea.containsMouse)

        border.color: cell.dropHere ? "#ffffff" : "#33333b"
        border.width: cell.dropHere ? 2 : deck.phone ? 1 : 0
        color: cellArea.pressed ? "#2e2e38" : deck.phone ? "#26262d" : cell.hovered ? "#292932" : (cue.isSet ? deck.pcSoft : "#16161b")
        radius: Math.round(deck.u * (deck.phone ? 0.3 : 0.45))

        Skin.Hotcue {
            id: cue

            group: cell.cellGroup
            hotcueNumber: cell.index + 1
        }
        // Phone: a cue was just set here: its colour can be chosen at once.
        property bool askColour: false

        Connections {
            function onIsSetChanged() {
                if (!cell.askColour)
                    return;
                cell.askColour = false;
                if (cue.isSet)
                    Qt.callLater(() => colorPopup.openFor(cell, cell.index));
            }

            target: cue
        }
        // Phone: the letter in the middle of the pad on its colour, the name below.
        Item {
            anchors.fill: parent
            visible: deck.phone

            Rectangle {
                anchors.centerIn: parent
                color: cue.isSet ? cue.color : "transparent"
                height: Math.round(Math.min(cell.height * 0.5, cell.width * 0.65))
                radius: Math.round(deck.u * 0.15)
                width: Math.round(height * 1.15)

                Text {
                    anchors.centerIn: parent
                    color: cue.isSet ? "#111111" : "#8a8a96"
                    font.pixelSize: Math.round(parent.height * 0.7)
                    font.weight: Font.DemiBold
                    text: String.fromCharCode(65 + cell.index)
                }
            }
            Text {
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Math.round(deck.u * 0.08)
                anchors.horizontalCenter: parent.horizontalCenter
                color: "#c8c8d0"
                elide: Text.ElideRight
                font.pixelSize: Math.min(Math.round(deck.f * 0.45), Math.round(cell.height * 0.19))
                horizontalAlignment: Text.AlignHCenter
                text: cell.name
                width: cell.width - Math.round(deck.u * 0.4)
            }
        }
        // Computer: the letter on its colour, next to it the name of the cue or where it lies.
        Rectangle {
            id: letterTile

            anchors.left: parent.left
            anchors.leftMargin: Math.round(Math.min((cell.height - height) / 2, deck.u * 0.4))
            anchors.verticalCenter: parent.verticalCenter
            color: cue.isSet ? cue.color : "transparent"
            height: Math.round(Math.min(cell.height * 0.68, deck.u * 1.5))
            radius: Math.round(deck.u * 0.25)
            visible: !deck.phone
            width: Math.round(height * 1.1)

            Text {
                anchors.centerIn: parent
                color: cue.isSet ? "#111111" : "#6a6a74"
                font.pixelSize: Math.round(parent.height * 0.72)
                font.weight: Font.DemiBold
                text: String.fromCharCode(65 + cell.index)
            }
        }
        Text {
            anchors.left: letterTile.right
            anchors.leftMargin: Math.round(deck.u * 0.4)
            anchors.right: colorButton.visible ? colorButton.left : parent.right
            anchors.rightMargin: colorButton.visible ? 0 : Math.round(deck.u * 0.2)
            anchors.verticalCenter: parent.verticalCenter
            color: cell.name !== "" ? "#e8e8ee" : "#a6a6b0"
            elide: Text.ElideRight
            font.pixelSize: Math.round(deck.f * 0.62)
            text: cell.name !== "" ? cell.name : cell.cueInfo ? deck.timeText(cell.cueInfo.position) : ""
            visible: !deck.phone
        }
        MouseArea {
            id: cellArea

            acceptedButtons: Qt.LeftButton | Qt.RightButton
            anchors.fill: parent
            enabled: deck.loadedOf(cell.cellGroup)
            hoverEnabled: !deck.phone
            // Phone: a tap sets / jumps, a long press opens colour, name and DELETE. While it
            // plays the jump comes with the touch, not when the finger leaves: QUANTIZE takes the
            // nearest beat, and the length of the tap was enough to make it the next one. A long
            // press goes back to where the track was.
            property bool jumped: false
            onClicked: {
                if (!deck.phone || jumped)
                    return;
                deck.chooseDeck(cell.cellGroup);
                cell.askColour = !cue.isSet;
                cue.activate = 1;
                cue.activate = 0;
            }
            onPressAndHold: {
                if (!deck.phone || !cue.isSet)
                    return;
                if (jumped)
                    cell.jumpBack();
                deck.chooseDeck(cell.cellGroup);
                colorPopup.openFor(cell, cell.index);
            }
            onPressed: mouse => {
                jumped = false;
                if (deck.phone) {
                    if (!cue.isSet || playControl.value <= 0 || !cell.ownDeck)
                        return;
                    jumped = true;
                    cell.beforePosition = positionControl.value;
                    cell.beforeTime = Date.now();
                    cell.beforePlaying = true;
                    cue.activate = 1;
                    cue.activate = 0;
                    return;
                }
                deck.chooseDeck(cell.cellGroup);
                if (mouse.button === Qt.LeftButton) {
                    cell.dragStart(mouse.x, mouse.y);
                    // (An empty pad: the cue that is set now is not dragged.)
                    draggable = cue.isSet;
                    cue.activate = 1;
                } else {
                    draggable = false;
                }
            }
            property bool draggable: false

            onCanceled: {
                if (!cell.dragEnd(false) && !deck.phone)
                    cue.activate = 0;
            }
            onPositionChanged: mouse => {
                if (pressed && draggable && !deck.phone)
                    cell.dragMove(mouse.x, mouse.y, true);
            }
            onReleased: mouse => {
                if (deck.phone || cell.dragEnd(true))
                    return;
                if (mouse.button === Qt.LeftButton) {
                    cue.activate = 0;
                } else {
                    cue.clear = 1;
                    cue.clear = 0;
                }
            }
        }
        // Colour and name of the hot cue: the pencil under the mouse (phone: a long press on the
        // pad).
        DJ.PlayerIcon {
            id: colorButton

            anchors.right: parent.right
            anchors.rightMargin: Math.round(deck.u * 0.2)
            anchors.verticalCenter: parent.verticalCenter
            color: colorArea.containsMouse ? "#ffffff" : "#a6a6b0"
            height: width
            name: "edit"
            visible: cue.isSet && (cell.hovered || cell.dragging)
            width: Math.round(deck.u * 0.7)

            MouseArea {
                id: colorArea

                anchors.fill: parent
                anchors.margins: -Math.round(deck.u * 0.3)
                hoverEnabled: true
                // (Dragged here the track does not jump at all.)
                property bool wasDragged: false

                onCanceled: cell.dragEnd(false)
                onClicked: {
                    if (wasDragged)
                        return;
                    deck.chooseDeck(cell.cellGroup);
                    colorPopup.openFor(cell, cell.index);
                }
                onPositionChanged: mouse => {
                    if (!pressed)
                        return;
                    const p = mapToItem(cell, mouse.x, mouse.y);
                    cell.dragMove(p.x, p.y, false);
                }
                onPressed: mouse => {
                    wasDragged = false;
                    deck.chooseDeck(cell.cellGroup);
                    const p = mapToItem(cell, mouse.x, mouse.y);
                    cell.dragStart(p.x, p.y);
                }
                onReleased: wasDragged = cell.dragEnd(true)
            }
        }
        // What is dragged, under the mouse.
        Rectangle {
            id: dragLabel

            border.color: "#ffffff"
            border.width: 1
            color: cue.color
            height: Math.round(cell.height * 0.8)
            radius: 3
            visible: cell.dragging
            width: Math.round(height * 1.6)
            z: 20

            Text {
                anchors.centerIn: parent
                color: "#111111"
                font.bold: true
                font.pixelSize: Math.round(parent.height * 0.65)
                text: String.fromCharCode(65 + cell.index)
            }
        }
    }

    // ---- header (phone): the track, BPM and key ----
    readonly property string keyText: deck.keyOfTrack(deck.track)
    function keyOfTrack(track) {
        const entry = deck.entryOfTrack(track);
        return entry ? deck.player.keyTextOf(entry.info) : String(track ? track.keyText || "" : "");
    }
    // Its entry in the queue of the player, or null.
    function entryOfTrack(track) {
        if (!track)
            return null;
        let wanted = String(track.trackLocationUrl || "");
        try {
            wanted = decodeURIComponent(wanted);
        } catch (e) {}
        for (const entry of deck.player.queue) {
            let url = String(entry.url);
            try {
                url = decodeURIComponent(url);
            } catch (e) {}
            if (url === wanted)
                return entry;
        }
        return null;
    }
    component HeadButton: Item {
        id: headButton

        property string icon: ""
        property bool on: false
        property bool main: false
        // Diameter in units.
        property real size: (main ? 2.3 : 1.7) * (deck.phone ? 1.3 : 1)
        signal clicked

        height: Math.round(deck.u * size)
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
    // Phone: down to the library, and deck 1, both decks or deck 2.
    Item {
        id: viewBar

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: deck.phone ? Math.round(deck.u * 2.7) : 0
        visible: deck.phone && !deck.collapsed

        Item {
            height: parent.height
            width: Math.round(deck.u * 4)

            DJ.PlayerIcon {
                color: "#c8c8d0"
                height: Math.round(deck.u * 1.6)
                name: "down"
                width: height
                x: Math.round(deck.u * 0.8)
                y: Math.round((parent.height - height) / 2)
            }
            MouseArea {
                anchors.fill: parent
                onClicked: deck.libraryRequested()
            }
        }
        // UTILITY, at the same place and size as in the library.
        Item {
            id: utilityButton

            anchors.right: parent.right
            height: parent.height
            width: Math.round(deck.u * 3.4)

            DJ.PlayerIcon {
                anchors.right: parent.right
                anchors.rightMargin: Math.round(deck.u * 0.8)
                anchors.verticalCenter: parent.verticalCenter
                color: deck.player.textMain
                height: Math.round(deck.u * 2.1)
                name: "more"
                width: height
            }
            MouseArea {
                anchors.fill: parent
                onClicked: deck.player.openUtility()
            }
        }
        Row {
            anchors.right: utilityButton.left

            Repeater {
                model: [{ t: "1", v: "[Channel1]" }, { t: "DUAL", v: "dual" }, { t: "2", v: "[Channel2]" }]

                Item {
                    id: viewTab

                    required property var modelData
                    readonly property bool on: modelData.v === "dual" ? deck.dual : !deck.dual && deck.group === modelData.v

                    height: viewBar.height
                    width: Math.round(deck.u * (modelData.v === "dual" ? 5 : 3.6))

                    Text {
                        anchors.centerIn: parent
                        color: viewTab.on ? "#ffffff" : "#8a8a96"
                        font.pixelSize: Math.round(deck.f * 0.85)
                        font.weight: Font.DemiBold
                        text: viewTab.modelData.t
                    }
                    Rectangle {
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: Math.round(deck.u * 0.2)
                        anchors.horizontalCenter: parent.horizontalCenter
                        color: deck.player.accent
                        height: 3
                        visible: viewTab.on
                        width: parent.width * 0.6
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: deck.showView(viewTab.modelData.v)
                    }
                }
            }
        }
    }
    // Only on the phone, and built when DUAL is used for the first time.
    property bool dualWanted: deck.dualActive
    onDualActiveChanged: if (dualActive) deck.dualWanted = true
    Loader {
        id: dualLoader

        active: deck.dualWanted
        anchors.bottom: parent.bottom
        anchors.bottomMargin: deck.bottomInset
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: viewBar.bottom
        visible: deck.dual && !deck.collapsed

        sourceComponent: DJ.PrepDual {
            active: deck.dualActive
            prep: deck
        }
    }
    Item {
        id: header

        // Phone with the list open: hidden, so nothing of it catches taps on the list
        // (clip only hides it).
        visible: deck.phone && deck.singleShown

        anchors.left: parent.left
        anchors.leftMargin: Math.round(deck.u * 0.8)
        anchors.right: parent.right
        anchors.rightMargin: Math.round(deck.u * 0.8)
        anchors.top: viewBar.bottom
        height: Math.round(deck.u * 4.3)

        // Phone: a tap on the title opens the library (the deck covers it).
        MouseArea {
            anchors.fill: parent
            enabled: deck.phone
            z: 10
            onClicked: deck.libraryRequested()
        }
        DJ.PlaylistButton {
            id: phonePlaylist

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            group: deck.group
            height: Math.round(deck.u * 2.4)
            prep: deck
            z: 11
        }
        Column {
            width: parent.width - (phonePlaylist.visible ? phonePlaylist.width + Math.round(deck.u * 0.8) : 0)
            y: Math.round((parent.height - height) / 2)

            Text {
                color: deck.loaded ? "#ffffff" : "#8a8a96"
                elide: Text.ElideRight
                font.pixelSize: Math.round(deck.f * 1.1)
                font.weight: Font.DemiBold
                text: deck.loaded && deck.track ? (deck.track.title || "?") : "PREPARATION"
                width: parent.width
            }
            Text {
                color: "#a6a6b0"
                elide: Text.ElideRight
                font.pixelSize: Math.round(deck.f * 0.88)
                text: deck.loaded && deck.track
                      ? (deck.track.artist || "") + (bpmControl.value > 0 ? "  ·  " + bpmControl.value.toFixed(2) : "") + (deck.keyText ? "  ·  " + deck.keyText : "")
                      : "tap here to choose a track"
                width: parent.width
            }
        }
    }

    // ---- the moving waveforms ----
    Column {
        id: lanes

        visible: deck.singleShown

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: deck.phone ? phoneTime.bottom : pcTop.bottom
        spacing: 2

        Lane {
            height: deck.fill ? deck.fillLaneHeight : Math.round(deck.u * (deck.twoDecks ? 3.8 : 6.6))
            laneGroup: deck.twoDecks ? "[Channel1]" : deck.group
        }
        Lane {
            height: deck.fill ? deck.fillLaneHeight : Math.round(deck.u * 3.8)
            laneGroup: "[Channel2]"
            visible: deck.twoDecks
        }
    }
    // Phone: the whole track with its cues (a tap jumps there).
    Row {
        id: overviewRow

        visible: deck.phone && deck.singleShown

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: header.bottom
        anchors.topMargin: deck.titleGap
        height: Math.round(deck.u * 2.6)

        Repeater {
            model: deck.phone ? [deck.group] : []

            Skin.WaveformOverview {
                required property string modelData

                alwaysInteractive: true
                backgroundColor: "#000000"
                group: modelData
                height: overviewRow.height
                width: overviewRow.width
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
        color: buttonArea.pressed ? "#34343e" : (lit ? Qt.rgba(litColor.r, litColor.g, litColor.b, 0.22) : (buttonArea.containsMouse ? "#22222a" : (deck.phone ? "#26262d" : "#16161b")))
        height: Math.round(deck.u * (deck.phone ? 2.9 : 1.45))
        opacity: deck.loaded || button.always ? 1 : 0.4
        radius: Math.round(deck.u * 0.3)
        width: Math.max(Math.round(deck.u * (deck.phone ? 3.0 : 2.0)), buttonText.implicitWidth + Math.round(deck.u * (deck.phone ? 1.4 : 0.9)))

        // Not the ToolTip of Qt: while that was shown, clicks on the button got lost.
        readonly property bool tipWanted: button.tip !== "" && buttonArea.containsMouse && !deck.phone
        onTipWantedChanged: tipWanted ? deck.player.hint.showFor(button, button.tip) : deck.player.hint.hideFor(button)

        Column {
            anchors.centerIn: parent
            width: parent.width - Math.round(deck.u * 0.4)

            Text {
                id: buttonText

                anchors.horizontalCenter: parent.horizontalCenter
                color: button.lit ? "#ffffff" : "#d4d4dc"
                font.pixelSize: Math.round(deck.f * (deck.phone ? 0.66 * (1 + (deck.pscale - 1) * 0.4) : 0.58))
                font.weight: deck.phone ? Font.Medium : Font.DemiBold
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

    // ================= computer =================
    // One deck is one block, always in the same order: the song, its waveforms, CUE / PLAY with
    // the hot cues, and in a quiet last row memory cues, loop, jump and beat grid.
    // 1 DECK: one block over the whole width. 2 DECKS: the moving waveforms on top of each
    // other (to compare the beats), below them two equal blocks side by side; every button
    // works on the deck it lies on. All rows keep their height whatever the track has (the list
    // below must not jump).
    readonly property real pcPad: Math.round(u * 0.8)
    readonly property real pcGap: Math.round(u * 0.35)
    readonly property real pcToolH: Math.round(u * 1.75)
    readonly property color pcSoft: "#1d1d24"

    // A flat button: a text and / or an icon.
    component PcButton: Rectangle {
        id: pcButton

        property string text: ""
        property string icon: ""
        property string tip: ""
        property bool lit: false
        property color litColor: deck.player.accent
        // Without a ground of its own (inside a stepper, round icons).
        property bool bare: false
        property bool usable: true
        property color textColor: "#d4d4dc"
        signal pressed
        signal released

        color: lit ? Qt.rgba(litColor.r, litColor.g, litColor.b, 0.24)
                   : pcButtonArea.pressed && usable ? "#3a3a46" : pcButtonArea.containsMouse && usable ? (bare ? "#2c2c36" : "#292932") : bare ? "transparent" : deck.pcSoft
        height: deck.pcToolH
        opacity: usable ? 1 : 0.4
        radius: Math.round(deck.u * 0.45)
        width: icon !== "" ? height : pcButtonText.implicitWidth + Math.round(deck.u * 1.2)

        // Not the ToolTip of Qt: while that was shown, clicks on the button got lost.
        readonly property bool tipWanted: pcButton.tip !== "" && pcButtonArea.containsMouse
        onTipWantedChanged: tipWanted ? deck.player.hint.showFor(pcButton, pcButton.tip) : deck.player.hint.hideFor(pcButton)

        Text {
            id: pcButtonText

            anchors.centerIn: parent
            color: pcButton.lit ? Qt.lighter(pcButton.litColor, 1.35) : pcButton.textColor
            font.pixelSize: Math.round(deck.f * 0.62)
            font.weight: Font.Medium
            text: pcButton.text
            visible: pcButton.icon === ""
        }
        DJ.PlayerIcon {
            anchors.centerIn: parent
            color: pcButton.lit ? pcButton.litColor : pcButtonArea.containsMouse ? "#ffffff" : "#b4b4be"
            height: Math.round(parent.height * 0.56)
            name: pcButton.icon !== "" ? pcButton.icon : "more"
            visible: pcButton.icon !== ""
            width: height
        }
        MouseArea {
            id: pcButtonArea

            anchors.fill: parent
            cursorShape: pcButton.usable ? Qt.PointingHandCursor : Qt.ArrowCursor
            enabled: pcButton.usable
            hoverEnabled: true
            onPressed: pcButton.pressed()
            onReleased: pcButton.released()
        }
    }
    // ‹ what › : the arrows go back and forward, the middle does it.
    component PcStepper: Rectangle {
        id: stepper

        property string text: ""
        property string tip: ""
        property string backTip: ""
        property string forwardTip: ""
        property bool lit: false
        property color litColor: deck.player.accent
        property color textColor: "#d4d4dc"
        property bool usable: true
        property bool backUsable: true
        property bool forwardUsable: true
        // The middle works also without a track.
        property bool middleUsable: usable
        // Fixed, so nothing moves when the text changes.
        property real middle: Math.round(deck.u * (narrow ? 3.4 : 4))
        property bool narrow: false
        readonly property real side: Math.round(deck.u * (narrow ? 1.25 : 1.6))
        readonly property alias middleItem: stepMiddle
        signal back
        signal forward
        signal act

        color: deck.pcSoft
        height: deck.pcToolH
        radius: Math.round(deck.u * 0.45)
        width: stepRow.width

        Row {
            id: stepRow

            PcButton {
                bare: true
                text: "‹"
                tip: stepper.backTip
                usable: stepper.usable && stepper.backUsable
                width: stepper.side
                onPressed: stepper.back()
            }
            PcButton {
                id: stepMiddle

                bare: true
                lit: stepper.lit
                litColor: stepper.litColor
                text: stepper.text
                textColor: stepper.textColor
                tip: stepper.tip
                usable: stepper.middleUsable
                width: stepper.middle
                onPressed: stepper.act()
            }
            PcButton {
                bare: true
                text: "›"
                tip: stepper.forwardTip
                usable: stepper.usable && stepper.forwardUsable
                width: stepper.side
                onPressed: stepper.forward()
            }
        }
    }
    // The volume of a deck.
    component PcVolume: Item {
        id: volume

        property string group: "[Channel1]"

        height: Math.round(deck.u * 1.6)
        width: Math.round(deck.u * 6)

        Mixxx.ControlProxy { id: volumeControl; group: volume.group; key: "volume" }

        DJ.PlayerIcon {
            id: volumeIcon

            anchors.verticalCenter: parent.verticalCenter
            color: "#9a9aa6"
            height: Math.round(deck.u * 1.1)
            level: volumeControl.value <= 0.001 ? 0 : (volumeControl.value < 0.34 ? 1 : (volumeControl.value < 0.67 ? 2 : 3))
            name: "volume"
            width: height
        }
        Rectangle {
            id: volumeLine

            anchors.left: volumeIcon.right
            anchors.leftMargin: Math.round(deck.u * 0.5)
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            color: Qt.rgba(1, 1, 1, 0.14)
            height: 3
            radius: 1.5

            Rectangle {
                color: "#d4d4dc"
                height: parent.height
                radius: height / 2
                width: parent.width * Math.max(0, Math.min(1, volumeControl.value))
            }
        }
        MouseArea {
            function set(x) {
                volumeControl.value = Math.max(0, Math.min(1, x / width));
            }

            anchors.fill: volumeLine
            anchors.bottomMargin: -Math.round(deck.u * 0.7)
            anchors.topMargin: -Math.round(deck.u * 0.7)
            cursorShape: Qt.PointingHandCursor
            onPositionChanged: mouse => {
                if (pressed)
                    set(mouse.x);
            }
            onPressed: mouse => set(mouse.x)
            onWheel: wheel => volumeControl.value = Math.max(0, Math.min(1, volumeControl.value + (wheel.angleDelta.y / 120) * 0.05))
        }
    }
    // What belongs to both decks, always at the top right: SHUFFLE, REPEAT, QUANTIZE, 1 or 2 decks.
    component PcTools: Row {
        spacing: deck.pcGap

        PcButton {
            bare: true
            icon: "shuffle"
            lit: deck.player.shuffle
            tip: "Shuffle"
            onPressed: deck.player.shuffle = !deck.player.shuffle
        }
        PcButton {
            bare: true
            icon: "repeat"
            lit: deck.player.repeat
            tip: "Repeat the song"
            onPressed: deck.player.repeat = !deck.player.repeat
        }
        PcButton {
            lit: deck.quantized
            text: "Q" + (deck.quantizeBeat !== "1" ? " " + deck.quantizeBeat : "")
            tip: "Quantize: cues and loops go onto the beat"
            onPressed: deck.setQuantize(deck.quantized ? 0 : 1)
        }
        Rectangle {
            color: deck.pcSoft
            height: deck.pcToolH
            radius: Math.round(deck.u * 0.45)
            width: deckChoice.width

            Row {
                id: deckChoice

                PcButton {
                    bare: true
                    lit: !deck.twoDecks
                    text: "1 deck"
                    onPressed: Qt.callLater(() => deck.twoDecks = false)
                }
                PcButton {
                    bare: true
                    lit: deck.twoDecks
                    text: "2 decks"
                    onPressed: Qt.callLater(() => deck.twoDecks = true)
                }
            }
        }
    }
    // The first row of a deck: which song, volume, BPM, key and time.
    component PcSong: Item {
        id: song

        property string group: "[Channel1]"
        // A small window with 2 DECKS: only what is left of the song, a short volume.
        readonly property bool narrow: width < deck.u * 42
        readonly property var track: deck.trackOf(group)
        readonly property bool loaded: deck.loadedOf(group)
        readonly property real elapsed: songLength.value * songPosition.value

        height: Math.round(deck.u * 2.5)

        Mixxx.ControlProxy { id: songPosition; group: song.group; key: "playposition" }
        Mixxx.ControlProxy { id: songLength; group: song.group; key: "duration" }
        Mixxx.ControlProxy { id: songBpm; group: song.group; key: "bpm" }

        // 2 DECKS: orange: songs from the list and the keys go to this deck.
        Rectangle {
            id: songNumber

            anchors.verticalCenter: parent.verticalCenter
            color: song.group === deck.group ? deck.player.accent : "#2a2a33"
            height: Math.round(deck.u * 1.8)
            radius: Math.round(deck.u * 0.45)
            visible: deck.twoDecks
            width: visible ? height : 0

            Text {
                anchors.centerIn: parent
                color: song.group === deck.group ? "#111111" : "#a6a6b0"
                font.pixelSize: Math.round(deck.f * 0.8)
                font.weight: Font.DemiBold
                text: song.group === "[Channel2]" ? "2" : "1"
            }
        }
        Column {
            anchors.left: songNumber.right
            anchors.leftMargin: songNumber.visible ? Math.round(deck.u * 0.7) : 0
            anchors.right: songVolume.left
            anchors.rightMargin: deck.u
            anchors.verticalCenter: parent.verticalCenter

            Text {
                color: song.loaded ? "#ffffff" : "#8a8a96"
                elide: Text.ElideRight
                font.pixelSize: Math.round(deck.f * 0.85)
                font.weight: Font.DemiBold
                text: song.track ? (song.track.title || "?") : deck.twoDecks ? "Deck " + (song.group === "[Channel2]" ? "2" : "1") : "PREPARATION"
                width: parent.width
            }
            Text {
                color: "#9a9aa6"
                elide: Text.ElideRight
                font.pixelSize: Math.round(deck.f * 0.65)
                text: song.track ? (song.track.artist || "") : deck.twoDecks ? "Drag a song here" : "Click a song in the list or drag it here"
                width: parent.width
            }
        }
        PcVolume {
            id: songVolume

            anchors.right: songBpmText.left
            anchors.rightMargin: Math.round(deck.u * (song.narrow ? 0.6 : 1.4))
            anchors.verticalCenter: parent.verticalCenter
            group: song.group
            width: Math.round(deck.u * (song.narrow ? 4 : 6))
        }
        // (Fixed widths: the numbers do not push the rest around.)
        Text {
            id: songBpmText

            anchors.right: songKey.left
            anchors.verticalCenter: parent.verticalCenter
            color: songBpmArea.containsMouse ? "#ffffff" : "#d4d4dc"
            font.pixelSize: Math.round(deck.f * 0.85)
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignRight
            text: song.loaded && songBpm.value > 0 ? songBpm.value.toFixed(2) : ""
            width: Math.round(deck.u * 3.8)

            readonly property bool tipWanted: songBpmArea.containsMouse
            onTipWantedChanged: tipWanted ? deck.player.hint.showFor(songBpmText, "BPM: click to type it in") : deck.player.hint.hideFor(songBpmText)

            MouseArea {
                id: songBpmArea

                anchors.fill: parent
                anchors.margins: -Math.round(deck.u * 0.2)
                cursorShape: Qt.PointingHandCursor
                enabled: songBpmText.text !== ""
                hoverEnabled: true
                onClicked: {
                    deck.chooseDeck(song.group);
                    bpmPopup.openFor(songBpmText);
                }
            }
        }
        Text {
            id: songKey

            anchors.right: songTime.left
            anchors.rightMargin: Math.round(deck.u * 0.4)
            anchors.verticalCenter: parent.verticalCenter
            color: "#ffffff"
            font.pixelSize: Math.round(deck.f * 0.85)
            font.weight: Font.Bold
            horizontalAlignment: Text.AlignRight
            text: song.loaded ? deck.keyOfTrack(song.track) : ""
            width: Math.round(deck.u * 3.2)
        }
        Text {
            id: songTime

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            color: "#b4b4be"
            font.family: "monospace"
            font.pixelSize: Math.round(deck.f * 0.7)
            horizontalAlignment: Text.AlignRight
            text: song.loaded ? (song.narrow ? "-" : deck.timeText(song.elapsed) + " / -") + deck.timeText(songLength.value - song.elapsed) : ""
            width: songTimeSize.width + 2

            TextMetrics {
                id: songTimeSize

                font: songTime.font
                text: song.narrow ? "-00:00" : "00:00 / -00:00"
            }
        }
    }
    // The rest of a deck: the whole track, CUE / PLAY with the hot cues, the last row.
    component PcDeck: Item {
        id: pc

        property string group: "[Channel1]"
        readonly property bool loaded: deck.loadedOf(group)
        readonly property var cues: pc.group === deck.group ? deck.cues : deck.otherCues
        readonly property var memory: cues.filter(c => c.index >= deck.firstMemory)
        readonly property real elapsed: pcLength.value * pcPosition.value
        readonly property var memoryHere: memory.find(c => Math.abs(c.position - elapsed) < 0.05) || null
        // The last row shows the beat grid instead.
        property bool gridOpen: false
        // A small window with 2 DECKS: shorter texts, less room between.
        readonly property bool narrow: width < deck.u * 42
        readonly property int padRows: deck.twoDecks ? 2 : 1
        readonly property real padH: Math.round(deck.u * (deck.twoDecks ? 1.75 : 2.6))

        // The functions of the deck view work on the chosen deck.
        function run(action) {
            deck.chooseDeck(pc.group);
            action();
        }

        height: pcColumn.height

        Mixxx.ControlProxy { id: pcPlay; group: pc.group; key: "play" }
        Mixxx.ControlProxy { id: pcCue; group: pc.group; key: "cue_default" }
        Mixxx.ControlProxy { id: pcPosition; group: pc.group; key: "playposition" }
        Mixxx.ControlProxy { id: pcLength; group: pc.group; key: "duration" }
        Mixxx.ControlProxy { id: pcBpm; group: pc.group; key: "bpm" }
        Mixxx.ControlProxy { id: pcLoopOn; group: pc.group; key: "loop_enabled" }
        Mixxx.ControlProxy { id: pcLoopSize; group: pc.group; key: "beatloop_size" }
        Mixxx.ControlProxy { id: pcLoopStart; group: pc.group; key: "loop_start_position" }

        Column {
            id: pcColumn

            spacing: Math.round(deck.u * 0.5)
            width: parent.width

            Skin.WaveformOverview {
                alwaysInteractive: true
                backgroundColor: "#000000"
                group: pc.group
                height: Math.round(deck.u * (deck.twoDecks ? 1.7 : 2.1))
                width: parent.width
            }
            Item {
                height: pc.padRows * pc.padH + (pc.padRows - 1) * deck.pcGap
                width: parent.width

                Row {
                    id: pcTransport

                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Math.round(deck.u * (pc.narrow ? 0.15 : 0.4))

                    PcButton {
                        anchors.verticalCenter: parent.verticalCenter
                        bare: true
                        icon: "prev"
                        radius: height / 2
                        tip: "Previous song"
                        onPressed: pc.run(() => deck.player.previous())
                    }
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        border.color: pcCueArea.pressed ? "#ffffff" : deck.player.accent
                        border.width: 2
                        color: pcCueArea.pressed ? Qt.rgba(1, 0.48, 0.1, 0.3) : pcCueArea.containsMouse ? Qt.rgba(1, 0.48, 0.1, 0.12) : "transparent"
                        height: Math.round(deck.u * 2.7)
                        opacity: pc.loaded ? 1 : 0.4
                        radius: height / 2
                        width: height

                        Text {
                            anchors.centerIn: parent
                            color: deck.player.accent
                            font.pixelSize: Math.round(deck.f * 0.6)
                            font.weight: Font.DemiBold
                            text: "CUE"
                        }
                        MouseArea {
                            id: pcCueArea

                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            enabled: pc.loaded
                            hoverEnabled: true
                            onCanceled: pcCue.value = 0
                            onPressed: {
                                deck.chooseDeck(pc.group);
                                pcCue.value = 1;
                            }
                            onReleased: pcCue.value = 0
                        }
                    }
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        color: pcPlayArea.pressed ? Qt.darker(deck.player.accent, 1.2) : pcPlayArea.containsMouse ? Qt.lighter(deck.player.accent, 1.1) : deck.player.accent
                        height: Math.round(deck.u * 2.7)
                        opacity: pc.loaded ? 1 : 0.4
                        radius: height / 2
                        width: height

                        DJ.PlayerIcon {
                            anchors.centerIn: parent
                            color: "#111111"
                            height: Math.round(parent.height * 0.42)
                            name: pcPlay.value > 0 ? "pause" : "play"
                            width: height
                        }
                        MouseArea {
                            id: pcPlayArea

                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            enabled: pc.loaded
                            hoverEnabled: true
                            onPressed: {
                                deck.chooseDeck(pc.group);
                                pcPlay.value = pcPlay.value > 0 ? 0 : 1;
                            }
                        }
                    }
                    PcButton {
                        anchors.verticalCenter: parent.verticalCenter
                        bare: true
                        icon: "next"
                        radius: height / 2
                        tip: "Next song"
                        onPressed: pc.run(() => deck.player.next(false))
                    }
                }
                Grid {
                    id: pcPads

                    readonly property real room: parent.width - x

                    columns: 8 / pc.padRows
                    spacing: deck.pcGap
                    x: pcTransport.width + Math.round(deck.u * (pc.narrow ? 0.4 : 1))

                    Repeater {
                        model: 8

                        CueCell {
                            cellGroup: pc.group
                            height: pc.padH
                            width: Math.floor((pcPads.room - (pcPads.columns - 1) * pcPads.spacing) / pcPads.columns)
                        }
                    }
                }
            }
            Item {
                height: deck.pcToolH
                width: parent.width

                // ---- memory cues, loop, jump ----
                PcStepper {
                    id: memoryStep

                    backTip: "Memory cue before"
                    backUsable: pc.memory.length > 0
                    forwardTip: "Next memory cue"
                    forwardUsable: pc.memory.length > 0
                    lit: pc.memoryHere !== null
                    litColor: deck.memoryColor
                    middle: Math.round(deck.u * (pc.narrow ? 4.7 : 5))
                    narrow: pc.narrow
                    text: "+ Memory"
                    textColor: "#ff9a94"
                    tip: "Memory cue at the play position (M)"
                    usable: pc.loaded
                    visible: !pc.gridOpen
                    onAct: pc.run(deck.setMemory)
                    onBack: pc.run(() => deck.callMemory(false))
                    onForward: pc.run(() => deck.callMemory(true))
                }
                // The memory cues of the track: a click jumps, right click or x deletes, the pencil
                // opens the name. More than fit: the wheel moves them.
                Flickable {
                    id: memoryFlick

                    // The one the track stands on is in sight.
                    function show(item) {
                        if (item.x < contentX)
                            contentX = item.x;
                        else if (item.x + item.width > contentX + width)
                            contentX = item.x + item.width - width;
                    }
                    function keepInside() {
                        contentX = Math.max(0, Math.min(contentX, contentWidth - width));
                    }

                    anchors.left: memoryStep.right
                    anchors.leftMargin: Math.round(deck.u * 0.5)
                    anchors.right: loopStep.left
                    anchors.rightMargin: Math.round(deck.u * (pc.narrow ? 0.4 : 0.8))
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    contentWidth: memoryChips.width
                    height: parent.height
                    interactive: false
                    visible: !pc.gridOpen

                    onContentWidthChanged: keepInside()
                    onWidthChanged: keepInside()

                    Row {
                        id: memoryChips

                        spacing: Math.round(deck.u * 0.2)

                        Repeater {
                            model: pc.memory

                            Rectangle {
                                id: chip

                                required property var modelData
                                readonly property bool here: Math.abs(modelData.position - pc.elapsed) < 0.05
                                readonly property bool hovered: chipArea.containsMouse || nameArea.containsMouse || dropArea.containsMouse

                                onHereChanged: if (here) memoryFlick.show(chip)

                                color: here ? Qt.rgba(0.88, 0.19, 0.19, 0.24) : hovered ? "#292932" : "transparent"
                                height: deck.pcToolH
                                radius: Math.round(deck.u * 0.45)
                                // (Room for the pencil and the x, which come with the mouse.)
                                width: chipText.x + chipText.implicitWidth + Math.round(deck.u * 2.4)

                                // The mark of the waveform.
                                Text {
                                    id: chipMark

                                    anchors.verticalCenter: parent.verticalCenter
                                    color: deck.memoryColor
                                    font.pixelSize: Math.round(deck.f * 0.5)
                                    text: "▼"
                                    x: Math.round(deck.u * 0.4)
                                }
                                Text {
                                    id: chipText

                                    anchors.verticalCenter: parent.verticalCenter
                                    color: chip.here || chip.hovered ? "#ffffff" : "#b4b4be"
                                    font.pixelSize: Math.round(deck.f * 0.6)
                                    text: deck.timeText(chip.modelData.position) + (chip.modelData.end >= 0 ? " Loop" : "") + (chip.modelData.label ? "  " + chip.modelData.label : "")
                                    x: chipMark.x + chipMark.width + Math.round(deck.u * 0.3)
                                }
                                MouseArea {
                                    id: chipArea

                                    function slot() {
                                        return memorySlots.itemAt(chip.modelData.index - deck.firstMemory);
                                    }

                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    hoverEnabled: true
                                    onClicked: mouse => pc.run(() => mouse.button === Qt.RightButton ? slot().remove() : slot().go())
                                }
                                DJ.PlayerIcon {
                                    id: chipName

                                    anchors.right: chipDelete.left
                                    anchors.rightMargin: Math.round(deck.u * 0.25)
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: nameArea.containsMouse ? "#ffffff" : "#a6a6b0"
                                    height: width
                                    name: "edit"
                                    visible: chip.hovered
                                    width: Math.round(deck.u * 0.8)

                                    MouseArea {
                                        id: nameArea

                                        anchors.fill: parent
                                        anchors.margins: -Math.round(deck.u * 0.12)
                                        cursorShape: Qt.PointingHandCursor
                                        hoverEnabled: true
                                        onClicked: pc.run(() => colorPopup.openFor(chip, chip.modelData.index))
                                    }
                                }
                                DJ.PlayerIcon {
                                    id: chipDelete

                                    anchors.right: parent.right
                                    anchors.rightMargin: Math.round(deck.u * 0.3)
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: dropArea.containsMouse ? "#ff6a5a" : "#a6a6b0"
                                    height: width
                                    name: "close"
                                    visible: chip.hovered
                                    width: Math.round(deck.u * 0.8)

                                    MouseArea {
                                        id: dropArea

                                        anchors.fill: parent
                                        anchors.margins: -Math.round(deck.u * 0.12)
                                        cursorShape: Qt.PointingHandCursor
                                        hoverEnabled: true
                                        onClicked: pc.run(() => chipArea.slot().remove())
                                    }
                                }
                            }
                        }
                    }
                    WheelHandler {
                        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                        enabled: memoryFlick.contentWidth > memoryFlick.width
                        onWheel: event => {
                            const by = event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x;
                            memoryFlick.contentX = Math.max(0, Math.min(memoryFlick.contentWidth - memoryFlick.width,
                                    memoryFlick.contentX - by / 120 * deck.u * 4));
                        }
                    }
                }
                PcStepper {
                    id: loopStep

                    anchors.right: reloopButton.left
                    anchors.rightMargin: reloopButton.width > 0 ? deck.pcGap : 0
                    narrow: pc.narrow
                    backTip: "Half as long (-)"
                    forwardTip: "Twice as long (+)"
                    lit: pcLoopOn.value > 0
                    litColor: "#3ddc84"
                    text: "Loop " + deck.sizeText(pcLoopSize.value)
                    tip: pcLoopOn.value > 0 ? "Leave the loop (L)" : "Loop of this many beats from here (L)"
                    usable: pc.loaded
                    visible: !pc.gridOpen
                    onAct: pc.run(() => deck.runKey("loop"))
                    onBack: pc.run(() => deck.stepLoop(false))
                    onForward: pc.run(() => deck.stepLoop(true))
                }
                PcButton {
                    id: reloopButton

                    // (No room for it: the key and the button of the loop are still there.)
                    readonly property bool fits: pc.width >= deck.u * 35

                    anchors.right: jumpStep.left
                    anchors.rightMargin: Math.round(deck.u * (pc.narrow ? 0.4 : 0.8))
                    text: "Reloop"
                    tip: "Back into the last loop"
                    usable: pc.loaded && pcLoopOn.value <= 0 && pcLoopStart.value >= 0
                    visible: !pc.gridOpen && fits
                    width: fits ? Math.round(deck.u * 4.1) : 0
                    onPressed: pc.run(() => deck.tap(reloopToggle))
                }
                PcStepper {
                    id: jumpStep

                    anchors.right: gridButton.left
                    anchors.rightMargin: Math.round(deck.u * (pc.narrow ? 0.4 : 0.8))
                    narrow: pc.narrow
                    backTip: "Back (left arrow)"
                    forwardTip: "Forward (right arrow)"
                    middleUsable: true
                    text: deck.jumpBars + (deck.jumpBars === 1 ? " bar" : " bars")
                    tip: "How far the arrows jump"
                    usable: pc.loaded
                    visible: !pc.gridOpen
                    onAct: jumpPopup.openFor(jumpStep.middleItem)
                    onBack: pc.run(deck.jumpBackward)
                    onForward: pc.run(deck.jumpForwards)
                }

                // ---- the beat grid, in the place of the row ----
                Row {
                    spacing: deck.pcGap
                    visible: pc.gridOpen

                    PcButton {
                        text: pc.narrow ? "‹ Move" : "‹ Move grid"
                        tip: "The grid a little earlier"
                        usable: pc.loaded
                        onPressed: pc.run(() => deck.tap(gridEarlier))
                    }
                    PcButton {
                        text: pc.narrow ? "1 here" : "First beat here"
                        tip: "The first beat of a bar is at the play position"
                        usable: pc.loaded
                        onPressed: pc.run(() => deck.tap(gridHere))
                    }
                    PcButton {
                        text: pc.narrow ? "Move ›" : "Move grid ›"
                        tip: "The grid a little later"
                        usable: pc.loaded
                        onPressed: pc.run(() => deck.tap(gridLater))
                    }
                    Item {
                        height: 1
                        width: pc.narrow ? 0 : Math.round(deck.u * 0.4)
                    }
                    PcButton {
                        id: setBpmButton

                        text: pc.narrow ? "BPM" : "Set BPM"
                        tip: "Type in the BPM; the first beat stays where it is"
                        usable: pc.loaded
                        onReleased: pc.run(() => bpmPopup.openFor(setBpmButton))
                    }
                    PcButton {
                        text: "½"
                        tip: "Half the BPM"
                        usable: pc.loaded
                        onPressed: pc.run(() => deck.tap(bpmHalve))
                    }
                    PcButton {
                        text: "×2"
                        tip: "Twice the BPM"
                        usable: pc.loaded
                        onPressed: pc.run(() => deck.tap(bpmDouble))
                    }
                    Item {
                        height: 1
                        width: pc.narrow ? 0 : Math.round(deck.u * 0.4)
                    }
                    PcButton {
                        text: "Undo"
                        tip: "Takes the last change of the grid back"
                        usable: pc.loaded
                        onPressed: pc.run(() => deck.tap(gridUndo))
                    }
                }
                PcButton {
                    id: gridButton

                    anchors.right: parent.right
                    lit: pc.gridOpen
                    text: "Grid"
                    tip: pc.gridOpen ? "Back to memory cues, loop and jump" : "Correct the beat grid and the BPM"
                    onPressed: pc.gridOpen = !pc.gridOpen
                }
            }
        }
    }

    // ---- the view: the song with the tools (2 DECKS: only the tools), the waveforms (lanes),
    // the decks ----
    Item {
        id: pcTop

        anchors.left: parent.left
        anchors.leftMargin: deck.pcPad
        anchors.right: parent.right
        anchors.rightMargin: deck.pcPad
        height: deck.phone ? 0 : Math.round(deck.u * (deck.twoDecks ? 2.5 : 3.1))
        visible: !deck.phone

        Loader {
            active: !deck.phone && !deck.twoDecks
            anchors.left: parent.left
            anchors.right: pcTools.left
            anchors.rightMargin: Math.round(deck.u * 1.6)
            anchors.verticalCenter: parent.verticalCenter
            sourceComponent: PcSong {
                group: deck.group
            }
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            color: "#8a8a96"
            font.pixelSize: Math.round(deck.f * 0.65)
            text: "Songs from the list go to deck " + (deck.group === "[Channel2]" ? "2" : "1")
            visible: deck.twoDecks
        }
        Loader {
            id: pcTools

            active: !deck.phone
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            sourceComponent: PcTools {}
        }
    }
    Row {
        id: pcDecks

        readonly property real blockWidth: deck.twoDecks ? Math.floor((width - spacing) / 2) : width

        anchors.left: parent.left
        anchors.leftMargin: deck.pcPad
        anchors.right: parent.right
        anchors.rightMargin: deck.pcPad
        anchors.top: lanes.bottom
        anchors.topMargin: Math.round(deck.u * (deck.twoDecks ? 0.6 : 0.15))
        spacing: Math.round(deck.u * 0.8)
        visible: !deck.phone

        Repeater {
            model: deck.phone ? [] : deck.twoDecks ? ["[Channel1]", "[Channel2]"] : [deck.group]

            Rectangle {
                id: block

                required property string modelData
                readonly property real pad: deck.twoDecks ? Math.round(deck.u * 0.7) : 0

                border.color: deck.twoDecks && deck.dropGroup === modelData ? deck.player.accent : "transparent"
                border.width: 2
                color: deck.twoDecks ? "#131318" : "transparent"
                height: blockColumn.height + (deck.twoDecks ? Math.round(deck.u * 0.4) + pad : 0)
                radius: Math.round(deck.u * 0.7)
                width: pcDecks.blockWidth

                // A click anywhere in the block chooses its deck.
                PointHandler {
                    onActiveChanged: {
                        if (active)
                            deck.chooseDeck(block.modelData);
                    }
                }
                Column {
                    id: blockColumn

                    spacing: Math.round(deck.u * 0.35)
                    width: parent.width - 2 * block.pad
                    x: block.pad
                    y: deck.twoDecks ? Math.round(deck.u * 0.4) : 0

                    PcSong {
                        group: block.modelData
                        visible: deck.twoDecks
                        width: parent.width
                    }
                    PcDeck {
                        group: block.modelData
                        width: parent.width
                    }
                }
            }
        }
    }

    // ================= phone: one deck, the buttons in two pages =================
    function sizeText(value) {
        return value >= 1 ? String(Math.round(value)) : "1/" + Math.round(1 / value);
    }
    // Loop size < >: changes the running loop, else the size of the next one.
    function stepLoop(up) {
        if (loopEnabled.value > 0) {
            deck.tap(up ? loopDouble : loopHalve);
            return;
        }
        loopSize.value = Math.max(1 / 32, Math.min(512, up ? loopSize.value * 2 : loopSize.value / 2));
    }
    // Bar.beat of the play position (from the first beat of the grid).
    readonly property string barText: {
        if (!deck.loaded || !deck.track || bpmControl.value <= 0)
            return "";
        const beats = (deck.elapsed - deck.track.firstBeatSeconds()) * bpmControl.value / 60;
        if (beats < 0)
            return "–";
        return (Math.floor(beats / 4) + 1) + "." + (Math.floor(beats) % 4 + 1) + " Bars";
    }
    component PhoneLabel: Text {
        color: "#6e6e78"
        font.letterSpacing: 1
        font.pixelSize: Math.round(deck.f * 0.5)
        height: Math.round(deck.u * 1.1 * (1 + (deck.pscale - 1) * 0.6))
        verticalAlignment: Text.AlignBottom
    }
    // A row of buttons of the same width.
    component PhoneRow: Row {
        id: phoneRow

        property real share: 1
        spacing: Math.round(deck.u * 0.25)
        width: parent ? parent.width : 0
    }
    // Remaining time, bar.beat, elapsed time.
    Item {
        id: phoneTime

        anchors.left: parent.left
        anchors.leftMargin: Math.round(deck.u * 0.5)
        anchors.right: parent.right
        anchors.rightMargin: Math.round(deck.u * 0.5)
        anchors.top: overviewRow.bottom
        height: deck.phone ? Math.round(deck.u * 1.4) : 0
        visible: deck.phone && deck.singleShown

        Text {
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            color: "#ececf1"
            font.family: "monospace"
            font.pixelSize: Math.round(deck.f * 0.7)
            text: deck.loaded ? "-" + deck.timeText(durationControl.value - deck.elapsed) : ""
        }
        Text {
            anchors.centerIn: parent
            color: "#5aa8ff"
            font.pixelSize: Math.round(deck.f * 0.7)
            text: deck.barText
        }
        Text {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            color: "#ececf1"
            font.family: "monospace"
            font.pixelSize: Math.round(deck.f * 0.7)
            text: deck.loaded ? deck.timeText(deck.elapsed) : ""
        }
    }
    // The two pages (the one not shown takes no input: covered things never react).
    Item {
        id: phonePanel

        readonly property real bw: (width - Math.round(deck.u * 0.25) * 3) / 4

        anchors.left: parent.left
        anchors.leftMargin: Math.round(deck.u * 0.6)
        anchors.right: parent.right
        anchors.rightMargin: Math.round(deck.u * 0.6)
        anchors.top: lanes.bottom
        height: deck.phone ? Math.max(cuesPage.implicitHeight, gridPage.implicitHeight) : 0
        visible: deck.phone && deck.singleShown

        Column {
            id: cuesPage

            enabled: deck.phonePage === "cues"
            opacity: enabled ? 1 : 0
            spacing: Math.round(deck.u * 0.25)
            width: parent.width

            PhoneLabel {
                text: "HOT CUES"
            }
            // All eight next to each other.
            Row {
                id: phoneCues

                spacing: Math.round(deck.u * 0.15)
                width: parent.width

                Repeater {
                    model: 8

                    CueCell {
                        cellGroup: deck.group
                        height: Math.round(Math.min(deck.rowH, width * 0.95))
                        width: (phoneCues.width - phoneCues.spacing * 7) / 8
                    }
                }
            }
            PhoneLabel {
                text: "MEMORY CUES"
            }
            PhoneRow {
                DeckButton {
                    height: deck.rowH
                    lit: deck.memoryHere() !== null
                    litColor: deck.memoryColor
                    text: "MEMORY"
                    width: phonePanel.bw
                    onPressed: deck.setMemory()
                }
                DeckButton {
                    height: deck.rowH
                    text: "‹ CALL"
                    width: phonePanel.bw
                    onPressed: deck.callMemory(false)
                }
                DeckButton {
                    height: deck.rowH
                    text: "CALL ›"
                    width: phonePanel.bw
                    onPressed: deck.callMemory(true)
                }
                DeckButton {
                    height: deck.rowH
                    opacity: deck.loaded && deck.memoryHere() !== null ? 1 : 0.4
                    text: "DELETE"
                    width: phonePanel.bw
                    onPressed: {
                        const c = deck.memoryHere();
                        if (c)
                            memorySlots.itemAt(c.index - deck.firstMemory).remove();
                    }
                }
            }
            PhoneLabel {
                text: "LOOP  ·  BEAT JUMP"
            }
            PhoneRow {
                DeckButton {
                    height: deck.rowH
                    text: "½"
                    width: phonePanel.bw
                    onPressed: deck.stepLoop(false)
                }
                DeckButton {
                    height: deck.rowH
                    lit: loopEnabled.value > 0
                    litColor: "#3ddc84"
                    text: "LOOP " + deck.sizeText(loopSize.value)
                    width: phonePanel.bw
                    onPressed: loopEnabled.value > 0 ? deck.tap(reloopToggle) : deck.tap(loopActivate)
                }
                DeckButton {
                    height: deck.rowH
                    text: "×2"
                    width: phonePanel.bw
                    onPressed: deck.stepLoop(true)
                }
                DeckButton {
                    height: deck.rowH
                    lit: loopEnabled.value > 0
                    litColor: "#3ddc84"
                    text: loopEnabled.value > 0 ? "EXIT" : "RELOOP"
                    width: phonePanel.bw
                    onPressed: deck.tap(reloopToggle)
                }
            }
            PhoneRow {
                DeckButton {
                    height: deck.rowH
                    text: "‹"
                    width: phonePanel.bw
                    onPressed: deck.jumpBackward()
                }
                DeckButton {
                    id: phoneJumpButton

                    always: true
                    height: deck.rowH
                    text: deck.jumpText
                    width: phonePanel.bw * 2 + Math.round(deck.u * 0.25)
                    onReleased: jumpPopup.openFor(phoneJumpButton)
                }
                DeckButton {
                    height: deck.rowH
                    text: "›"
                    width: phonePanel.bw
                    onPressed: deck.jumpForwards()
                }
            }
        }
        Column {
            id: gridPage

            enabled: deck.phonePage === "grid"
            opacity: enabled ? 1 : 0
            spacing: Math.round(deck.u * 0.25)
            width: parent.width

            PhoneLabel {
                text: "TEMPO"
            }
            PhoneRow {
                Rectangle {
                    border.color: "#3a3a44"
                    color: "#0d0d10"
                    height: deck.rowH
                    radius: Math.round(deck.u * 0.3)
                    width: phonePanel.bw

                    Text {
                        anchors.centerIn: parent
                        color: "#ffffff"
                        font.pixelSize: Math.round(deck.f * 0.95)
                        font.weight: Font.DemiBold
                        text: deck.loaded && bpmControl.value > 0 ? bpmControl.value.toFixed(2) : "–"
                    }
                    // A tap: type the BPM in.
                    DJ.PlayerIcon {
                        anchors.right: parent.right
                        anchors.rightMargin: Math.round(deck.u * 0.2)
                        anchors.top: parent.top
                        anchors.topMargin: Math.round(deck.u * 0.2)
                        color: deck.player.accent
                        height: Math.round(deck.u * 0.65)
                        name: "edit"
                        visible: deck.loaded
                        width: height
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: deck.loaded
                        onClicked: bpmPopup.openFor(parent)
                    }
                }
                DeckButton {
                    height: deck.rowH
                    text: "BPM ×2"
                    width: phonePanel.bw
                    onPressed: deck.tap(bpmDouble)
                }
                DeckButton {
                    height: deck.rowH
                    text: "BPM ½"
                    width: phonePanel.bw
                    onPressed: deck.tap(bpmHalve)
                }
                DeckButton {
                    height: deck.rowH
                    text: "TAP"
                    width: phonePanel.bw
                    onPressed: deck.tap(bpmTap)
                }
            }
            PhoneRow {
                DeckButton {
                    height: deck.rowH
                    text: "− 0.01"
                    width: phonePanel.bw
                    onPressed: deck.tap(bpmSlower)
                }
                DeckButton {
                    height: deck.rowH
                    text: "+ 0.01"
                    width: phonePanel.bw
                    onPressed: deck.tap(bpmFaster)
                }
                DeckButton {
                    height: deck.rowH
                    text: "UNDO"
                    width: phonePanel.bw * 2 + Math.round(deck.u * 0.25)
                    onPressed: deck.tap(gridUndo)
                }
            }
            PhoneLabel {
                text: "POSITION"
            }
            PhoneRow {
                DeckButton {
                    height: Math.round(deck.rowH * 1.25)
                    lit: true
                    text: "1 HERE"
                    width: phonePanel.bw * 2 + Math.round(deck.u * 0.25)
                    onPressed: deck.tap(gridHere)
                }
                DeckButton {
                    height: Math.round(deck.rowH * 1.25)
                    text: "‹ GRID"
                    width: phonePanel.bw
                    onPressed: deck.tap(gridEarlier)
                }
                DeckButton {
                    height: Math.round(deck.rowH * 1.25)
                    text: "GRID ›"
                    width: phonePanel.bw
                    onPressed: deck.tap(gridLater)
                }
            }
        }
    }
    // Back, CUE, PLAY, next (shuffle and repeat are in the player).
    Item {
        id: phoneBar

        anchors.bottom: phoneTabBar.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: deck.phone ? Math.round(deck.u * 5.0) : 0
        visible: deck.phone && deck.singleShown

        Row {
            anchors.centerIn: parent
            spacing: Math.round(deck.u * 1.3)

            HeadButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "prev"
                size: 3.7
                onClicked: deck.player.previous()
            }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                border.color: cueArea.pressed ? deck.player.accent : "#8a8a96"
                border.width: 2
                color: "transparent"
                height: Math.round(deck.u * 4.5)
                opacity: deck.loaded ? 1 : 0.4
                radius: height / 2
                width: height

                Text {
                    anchors.centerIn: parent
                    color: deck.player.accent
                    font.pixelSize: Math.round(deck.f * 1.05)
                    font.weight: Font.DemiBold
                    text: "CUE"
                }
                MouseArea {
                    id: cueArea

                    anchors.fill: parent
                    enabled: deck.loaded
                    onPressed: cueControl.value = 1
                    onReleased: cueControl.value = 0
                    onCanceled: cueControl.value = 0
                }
            }
            HeadButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: playControl.value > 0 ? "pause" : "play"
                main: true
                size: 4.5
                onClicked: if (deck.loaded) playControl.value = playControl.value > 0 ? 0 : 1
            }
            HeadButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "next"
                size: 3.7
                onClicked: deck.player.next(false)
            }
        }
    }
    // The two pages.
    Row {
        id: phoneTabBar

        anchors.bottom: parent.bottom
        anchors.bottomMargin: deck.bottomInset
        anchors.left: parent.left
        anchors.right: parent.right
        height: deck.phone ? Math.round(deck.u * 2.6) : 0
        visible: deck.phone && deck.singleShown

        Repeater {
            model: [{ id: "cues", t: "CUES  ·  LOOPS" }, { id: "grid", t: "BEAT GRID" }]

            Item {
                id: pageTab

                required property var modelData
                readonly property bool on: deck.phonePage === modelData.id

                height: phoneTabBar.height
                width: phoneTabBar.width / 2

                Rectangle {
                    color: pageTab.on ? deck.player.accent : "#2a2a30"
                    height: pageTab.on ? 3 : 1
                    width: parent.width
                }
                Text {
                    anchors.centerIn: parent
                    color: pageTab.on ? deck.player.accent : "#8a8a96"
                    font.letterSpacing: 1
                    font.pixelSize: Math.round(deck.f * 0.62)
                    font.weight: Font.DemiBold
                    text: pageTab.modelData.t
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: deck.phonePage = pageTab.modelData.id
                }
            }
        }
    }

    DJ.PlaylistSheet {
        id: playlistSheet

        prep: deck
    }
    // A short message (nothing to tap).
    Rectangle {
        id: message

        function show(text) {
            messageText.text = text;
            messageTimer.restart();
        }

        anchors.horizontalCenter: parent.horizontalCenter
        border.color: deck.player.accent
        border.width: 1
        color: "#22222a"
        height: messageText.implicitHeight + Math.round(deck.u * 1.2)
        radius: height / 2
        visible: messageTimer.running
        width: Math.min(parent.width - 2 * deck.u, messageText.implicitWidth + Math.round(deck.u * 2.4))
        y: Math.round(parent.height * 0.3)
        z: 90

        Timer {
            id: messageTimer

            interval: 2200
        }
        Text {
            id: messageText

            anchors.centerIn: parent
            color: "#ffffff"
            elide: Text.ElideRight
            font.pixelSize: Math.round(deck.f * 0.8)
            width: Math.min(implicitWidth, deck.width - Math.round(deck.u * 4))
        }
    }
    // ---- how far the jump buttons go ----
    Popup {
        id: jumpPopup

        readonly property real pf: deck.phone ? 1.5 : 1

        function openFor(item) {
            const point = item.mapToItem(deck, 0, 0);
            jumpPopup.x = deck.phone ? Math.round((deck.width - jumpPopup.implicitWidth) / 2)
                                     : Math.max(0, Math.min(point.x, deck.width - jumpPopup.implicitWidth));
            // Phone: above the button, under the thumb.
            jumpPopup.y = deck.phone ? Math.max(0, Math.round(point.y - jumpPopup.implicitHeight - deck.u * 0.3))
                                     : point.y + item.height + Math.round(deck.u * 0.2);
            jumpPopup.open();
        }

        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        dim: false
        focus: true
        modal: true
        padding: Math.round(deck.u * (deck.phone ? 0.8 : 0.5))

        background: Rectangle {
            border.color: "#3a3a44"
            border.width: 1
            color: "#1c1c22"
            radius: Math.round(deck.u * 0.3)
        }

        Column {
            spacing: Math.round(deck.u * 0.4 * jumpPopup.pf)

            Text {
                color: "#8a8a96"
                font.letterSpacing: 1
                font.pixelSize: Math.round(deck.f * 0.5 * jumpPopup.pf)
                text: "JUMP"
            }
            Row {
                spacing: Math.round(deck.u * 0.25 * jumpPopup.pf)

                Repeater {
                    model: [1, 2, 4, 8]

                    DeckButton {
                        required property int modelData

                        always: true
                        lit: deck.jumpBars === modelData
                        text: modelData + (modelData === 1 ? " BAR" : " BARS")
                        width: Math.round(deck.u * (deck.phone ? 4.6 : 3.4))
                        onReleased: {
                            deck.setJumpBars(modelData);
                            jumpPopup.close();
                        }
                    }
                }
            }
        }
    }

    // ---- the BPM of the beat grid, typed in ----
    Popup {
        id: bpmPopup

        readonly property real pf: deck.phone ? 1.5 : 1
        readonly property real entered: Number(bpmField.text.trim().replace(",", "."))
        readonly property bool valid: bpmField.text.trim() !== "" && entered >= 30 && entered <= 300

        function openFor(item) {
            bpmField.text = bpmControl.value > 0 ? bpmControl.value.toFixed(2) : "";
            const point = item.mapToItem(deck, 0, item.height);
            bpmPopup.x = deck.phone ? Math.round((deck.width - bpmPopup.implicitWidth) / 2)
                                    : Math.max(0, Math.min(point.x, deck.width - bpmPopup.implicitWidth));
            // Phone: high enough for the keyboard below it.
            bpmPopup.y = deck.phone ? Math.round(deck.height * 0.12) : point.y + Math.round(deck.u * 0.2);
            bpmPopup.open();
            bpmField.forceActiveFocus();
            bpmField.selectAll();
        }
        function accept() {
            if (!bpmPopup.valid)
                return;
            if (Math.abs(bpmPopup.entered - bpmControl.value) >= 0.005) {
                bpmSet.value = bpmPopup.entered;
                bpmSet.value = 0;
            }
            bpmPopup.close();
        }

        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        dim: false
        focus: true
        modal: true
        padding: Math.round(deck.u * (deck.phone ? 0.8 : 0.5))

        background: Rectangle {
            border.color: "#3a3a44"
            border.width: 1
            color: "#1c1c22"
            radius: Math.round(deck.u * 0.3)
        }

        Column {
            spacing: Math.round(deck.u * 0.4 * bpmPopup.pf)

            Text {
                color: "#8a8a96"
                font.letterSpacing: 1
                font.pixelSize: Math.round(deck.f * 0.5 * bpmPopup.pf)
                text: "BPM  (30 – 300)"
            }
            TextField {
                id: bpmField

                color: bpmPopup.valid || text.trim() === "" ? "#ffffff" : "#ff8a94"
                font.pixelSize: Math.round(deck.f * 0.9 * bpmPopup.pf)
                horizontalAlignment: TextInput.AlignHCenter
                inputMethodHints: Qt.ImhFormattedNumbersOnly
                maximumLength: 7
                selectByMouse: true
                width: Math.round(deck.u * 7.5 * bpmPopup.pf)

                background: Rectangle {
                    border.color: bpmField.activeFocus ? deck.player.accent : "#3a3a44"
                    border.width: 1
                    color: "#0d0d10"
                    radius: Math.round(deck.u * 0.25)
                }
                validator: RegularExpressionValidator {
                    regularExpression: /[0-9]{0,3}([.,][0-9]{0,3})?/
                }

                onAccepted: bpmPopup.accept()
            }
            Row {
                spacing: Math.round(deck.u * 0.25 * bpmPopup.pf)

                DeckButton {
                    always: true
                    text: "CANCEL"
                    width: Math.round((bpmField.width - parent.spacing) / 2)
                    onReleased: bpmPopup.close()
                }
                DeckButton {
                    always: true
                    lit: bpmPopup.valid
                    text: "SET"
                    width: Math.round((bpmField.width - parent.spacing) / 2)
                    onReleased: bpmPopup.accept()
                }
            }
        }
    }

    // ---- colour of a hot cue (the 16 colours of rekordbox; Reset: green) ----
    Popup {
        id: colorPopup

        // The cue (index of hotcue_<index + 1>); memory cues (16 and up) have no colour here.
        property int cueIndex: 0
        readonly property bool hotCue: cueIndex < deck.firstMemory
        readonly property int hotcue: cueIndex + 1
        readonly property var colors: [0xDE44CF, 0xB432FF, 0xAA72FF, 0x6473FF, 0x305AFF, 0x50B4FF, 0x00E0FF, 0x1FA392, 0x10B176, 0x28E214, 0xA5E116, 0xB4BE04, 0xC3AF04, 0xE0641B, 0xE62828, 0xFF127B]
        // Reset: the standard colour (cuecontrol.cpp gives it to new hot cues).
        readonly property int noColor: 0x28E214
        readonly property int perRow: 4
        readonly property int gap: Math.round(deck.u * 0.3)
        // Phone: big enough for a finger, about two thirds of the width.
        readonly property int cell: deck.phone ? Math.round(Math.min(deck.width * 0.16, deck.height * 0.1)) : Math.round(deck.u * 2.2)
        readonly property real pf: deck.phone ? 1.5 : 1.2
        // Below what was clicked (computer).
        property point below: Qt.point(0, 0)

        function hex(value) {
            return "#" + value.toString(16).padStart(6, "0");
        }
        function openFor(item, index) {
            colorPopup.cueIndex = index;
            const c = deck.cueOf(index);
            nameField.text = c ? c.label : "";
            colorPopup.below = item.mapToItem(deck, 0, item.height);
            colorPopup.open();
            if (!deck.phone) {
                nameField.forceActiveFocus();
                nameField.selectAll();
            }
        }
        function storeName() {
            const c = deck.cueOf(colorPopup.cueIndex);
            if (deck.track && c && c.label !== nameField.text.trim())
                deck.track.setCueLabel(colorPopup.cueIndex, nameField.text);
        }

        // (Bound, not set at opening: its size is only known once it was shown.)
        x: deck.phone ? Math.round((deck.width - width) / 2)
                      : Math.max(0, Math.min(below.x, deck.width - width))
        y: deck.phone ? Math.max(0, Math.round((deck.height - height) / 2))
                      : below.y + Math.round(deck.u * 0.2)

        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        dim: false
        focus: true
        modal: true
        // The name was stored already (the cue is on another pad now).
        property bool nameStored: false
        onAboutToShow: colorPopup.nameStored = false
        onClosed: if (!colorPopup.nameStored) colorPopup.storeName()
        padding: Math.round(deck.u * (deck.phone ? 0.8 : 0.5))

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
        Mixxx.ControlProxy {
            id: popupClear

            group: deck.group
            key: "hotcue_" + colorPopup.hotcue + "_clear"
        }

        Column {
            spacing: Math.round(deck.u * 0.35 * colorPopup.pf)

            Text {
                color: "#8a8a96"
                font.letterSpacing: 1
                font.pixelSize: Math.round(deck.f * 0.5 * colorPopup.pf)
                text: colorPopup.hotCue ? "HOT CUE " + String.fromCharCode(65 + colorPopup.cueIndex) : "MEMORY CUE"
            }
            TextField {
                id: nameField

                color: "#ffffff"
                font.pixelSize: Math.round(deck.f * 0.62 * colorPopup.pf)
                maximumLength: 60
                placeholderText: "Name"
                placeholderTextColor: "#5a5a64"
                width: colorPopup.cell * colorPopup.perRow + colorPopup.gap * (colorPopup.perRow - 1)

                background: Rectangle {
                    border.color: nameField.activeFocus ? deck.player.accent : "#3a3a44"
                    border.width: 1
                    color: "#121216"
                    radius: Math.round(deck.u * 0.15)
                }

                onAccepted: colorPopup.close()
            }
            Grid {
                columns: colorPopup.perRow
                visible: colorPopup.hotCue
                spacing: colorPopup.gap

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
            // The pad of the cue: another letter moves it there (the two change places).
            Item {
                height: moveLabel.implicitHeight
                visible: colorPopup.hotCue
                width: nameField.width

                Text {
                    id: moveLabel

                    color: "#8a8a96"
                    font.letterSpacing: 1
                    font.pixelSize: Math.round(deck.f * 0.62 * colorPopup.pf)
                    text: "MOVE TO"
                }
                Text {
                    anchors.right: parent.right
                    color: sortArea.containsMouse ? "#ffffff" : deck.player.accent
                    font.pixelSize: Math.round(deck.f * 0.64 * colorPopup.pf)
                    font.weight: Font.DemiBold
                    text: deck.phone ? "SORT BY TIME" : "SORT"

                    MouseArea {
                        id: sortArea

                        anchors.fill: parent
                        anchors.margins: -Math.round(deck.u * (deck.phone ? 0.45 : 0.15))
                        hoverEnabled: true
                        onClicked: {
                            // (The name belongs to the cue on its old pad.)
                            colorPopup.storeName();
                            colorPopup.nameStored = true;
                            colorPopup.close();
                            deck.sortHotCues();
                        }
                    }
                }
            }
            Row {
                spacing: Math.round(colorPopup.gap / 2)
                visible: colorPopup.hotCue

                Repeater {
                    model: 8

                    Rectangle {
                        id: moveCell

                        required property int index
                        readonly property var there: colorPopup.opened ? deck.cueOf(index) : null
                        readonly property bool here: index === colorPopup.cueIndex

                        border.color: here ? "#ffffff" : "#3a3a44"
                        border.width: here ? 2 : 1
                        color: there ? colorPopup.hex(there.color) : (moveArea.containsMouse ? "#3a3a46" : "#26262d")
                        height: Math.round(colorPopup.cell * 0.75)
                        radius: Math.round(deck.u * 0.15)
                        width: (nameField.width - 7 * parent.spacing) / 8

                        Text {
                            anchors.centerIn: parent
                            color: moveCell.there ? "#111111" : "#a6a6b0"
                            font.pixelSize: Math.round(parent.height * 0.5)
                            font.weight: Font.DemiBold
                            text: String.fromCharCode(65 + moveCell.index)
                        }
                        MouseArea {
                            id: moveArea

                            anchors.fill: parent
                            hoverEnabled: !deck.phone
                            onClicked: {
                                if (moveCell.here)
                                    return;
                                const from = colorPopup.cueIndex;
                                colorPopup.storeName();
                                colorPopup.nameStored = true;
                                colorPopup.close();
                                deck.moveHotCue(from, moveCell.index);
                            }
                        }
                    }
                }
            }
            // Phone: no right click, the cue is deleted here.
            Row {
                spacing: Math.round(deck.u * 1.5)

                Text {
                    color: resetArea.containsMouse ? "#d4d4dc" : deck.phone ? "#a8a8b4" : "#6e6e78"
                    font.pixelSize: Math.round(deck.f * 0.74 * colorPopup.pf)
                    text: "Reset"
                    visible: colorPopup.hotCue

                    MouseArea {
                        id: resetArea

                        anchors.fill: parent
                        anchors.margins: -Math.round(deck.u * (deck.phone ? 0.5 : 0.2))
                        hoverEnabled: true
                        onClicked: {
                            popupColor.value = colorPopup.noColor;
                            colorPopup.close();
                        }
                    }
                }
                Text {
                    color: "#ff6a5a"
                    font.pixelSize: Math.round(deck.f * 0.74 * colorPopup.pf)
                    font.weight: Font.DemiBold
                    text: "DELETE"
                    visible: deck.phone

                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -Math.round(deck.u * 0.5)
                        onClicked: {
                            popupClear.value = 1;
                            popupClear.value = 0;
                            colorPopup.close();
                        }
                    }
                }
            }
        }
    }

    // ---- keyboard (also without a DJ mixer): what a key of PrepKeys does ----
    function runKey(id) {
        const number = Number(id.slice(-1));
        if (id === "play") {
            playControl.value = playControl.value > 0 ? 0 : 1;
        } else if (id === "cue") {
            deck.tap(cueControl);
        } else if (id === "back") {
            deck.jumpBackward();
        } else if (id === "forward") {
            deck.jumpForwards();
        } else if (id === "quantize") {
            deck.setQuantize(quantizeControl.value > 0 ? 0 : 1);
        } else if (id === "memory") {
            deck.setMemory();
        } else if (id === "loop") {
            deck.tap(loopEnabled.value > 0 ? reloopToggle : loopActivate);
        } else if (id === "loophalf" || id === "loopdouble") {
            deck.stepLoop(id === "loopdouble");
        } else if (id === "hotnext") {
            deck.setNextHotCue();
        } else if (id.startsWith("hot")) {
            keyCues.itemAt(number - 1).press();
        } else if (id.startsWith("clear")) {
            keyCues.itemAt(number - 1).clear();
        }
    }
    // The first free one of the hot cues 1 to 8 at the play position (not twice at one place).
    function setNextHotCue() {
        let free = null;
        for (let i = 0; i < 8; ++i) {
            const item = keyCues.itemAt(i);
            const cue = deck.cueOf(i);
            if (item.isSet && cue && Math.abs(cue.position - deck.elapsed) < 0.02) {
                message.show("Hot cue " + (i + 1) + " is already here");
                return;
            }
            if (!item.isSet && !free)
                free = item;
        }
        if (free)
            free.press();
        else
            message.show("All 8 hot cues are set");
    }
    Repeater {
        id: keyCues

        model: 8

        Item {
            id: keyCue

            required property int index
            readonly property bool isSet: keyHotcue.isSet

            function press() {
                keyHotcue.activate = 1;
                keyHotcue.activate = 0;
            }
            function clear() {
                if (keyHotcue.isSet)
                    deck.tap(keyClear);
            }

            Skin.Hotcue {
                id: keyHotcue

                group: deck.group
                hotcueNumber: keyCue.index + 1
            }
            Mixxx.ControlProxy {
                id: keyClear

                group: deck.group
                key: "hotcue_" + (keyCue.index + 1) + "_clear"
            }
        }
    }

    // ---- phone, list open: one bar instead of the deck (a tap goes back to it) ----
    Rectangle {
        anchors.fill: parent
        color: "#121218"
        visible: deck.collapsed
        z: 100

        Column {
            anchors.left: parent.left
            anchors.leftMargin: Math.round(deck.u * 0.8)
            anchors.right: deck.dual ? deckChoice.left : deckBackButton.left
            anchors.rightMargin: deck.u
            anchors.verticalCenter: parent.verticalCenter
            spacing: Math.round(deck.u * 0.1)

            Text {
                color: deck.player.accent
                elide: Text.ElideRight
                font.letterSpacing: deck.dual ? 1 : 0
                font.pixelSize: Math.round(deck.f * 0.72)
                font.weight: Font.DemiBold
                width: parent.width
                text: deck.dual ? "LOAD INTO DECK " + (deck.group === "[Channel2]" ? "2" : "1") : "PREPARATION  ·  choose a track"
            }
            Text {
                color: "#ffffff"
                elide: Text.ElideRight
                font.pixelSize: Math.round(deck.f * 1.0)
                font.weight: Font.DemiBold
                text: deck.loaded && deck.track ? (deck.track.title || "?") : "no track loaded"
                width: parent.width
            }
            // BPM and key first: only the artist is cut off when there is no room.
            Text {
                color: "#c8c8d0"
                elide: Text.ElideRight
                font.pixelSize: Math.round(deck.f * 0.82)
                text: !deck.loaded || !deck.track ? "" : [bpmControl.value > 0 ? bpmControl.value.toFixed(2) + " BPM" : "", deck.keyText, deck.track.artist || ""].filter(t => t !== "").join("  ·  ")
                visible: text !== ""
                width: parent.width
            }
        }
        Rectangle {
            id: deckBackButton

            anchors.right: parent.right
            anchors.rightMargin: Math.round(deck.u * 0.8)
            anchors.verticalCenter: parent.verticalCenter
            border.color: deck.player.accent
            color: Qt.rgba(deck.player.accent.r, deck.player.accent.g, deck.player.accent.b, 0.2)
            height: Math.round(deck.u * 3.4)
            radius: Math.round(deck.u * 0.5)
            width: deckBackText.implicitWidth + Math.round(deck.u * 1.6)

            Text {
                id: deckBackText

                anchors.centerIn: parent
                color: "#ffffff"
                font.pixelSize: Math.round(deck.f * 0.85)
                font.weight: Font.DemiBold
                text: "DECK"
            }
        }
        MouseArea {
            anchors.fill: parent
            onClicked: deck.deckRequested()
        }
        // DUAL: the deck a track from the list goes to.
        Row {
            id: deckChoice

            anchors.right: deckBackButton.left
            anchors.rightMargin: Math.round(deck.u * 0.5)
            anchors.verticalCenter: parent.verticalCenter
            spacing: Math.round(deck.u * 0.3)
            visible: deck.dual

            Repeater {
                model: ["[Channel1]", "[Channel2]"]

                Rectangle {
                    id: choice

                    required property int index
                    required property string modelData
                    readonly property bool on: deck.group === modelData

                    border.color: on ? deck.player.accent : "#3a3a44"
                    color: on ? deck.player.accent : "#26262d"
                    height: Math.round(deck.u * 3.4)
                    radius: Math.round(deck.u * 0.5)
                    width: Math.round(deck.u * 3.2)

                    Text {
                        anchors.centerIn: parent
                        color: choice.on ? "#111111" : "#d4d4dc"
                        font.pixelSize: Math.round(deck.f * 1.2)
                        font.weight: Font.Bold
                        text: String(choice.index + 1)
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: deck.chooseDeck(choice.modelData)
                    }
                }
            }
        }
    }
}
