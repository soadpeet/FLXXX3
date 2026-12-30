import "../" as Skin
import "../AdvSettings"
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls
import QtQuick.Window
import "../Theme"
import "." as DJ

// Single-view touch UI for the FLXXX3, modelled on the XDJ-RX3
// performance screen: status bar, overview and main waveforms of both decks,
// a panel per deck. Pressing the controller's BROWSE knob lays the library over
// the waveform area, pressing it again closes it; turning it scrolls the list.
// The library also closes after a track was loaded or after a few seconds
// without browsing.
Item {
    id: root

    required property ApplicationWindow applicationWindow
    // Warm-up of the font for the special characters of the UI (the triangles of the intro and
    // outro marks, the stars, the arrows). The first text with a character that the font does
    // not have makes Android look through all system fonts: 0.4 s to 2.5 s on the GUI thread,
    // visible as a hang (the first loop, the first library list). Done here once at the start,
    // for the normal and the bold font.
    Text {
        visible: false
        text: "\u25e2\u25e3\u2605\u2606\u2191\u2212\u00b1\u2193"
        Component.onCompleted: {
            const t0 = Date.now();
            font.pixelSize = 18;
            console.log("FLXXX3 glyph warm-up (normal)", Date.now() - t0, "ms", contentWidth);
        }
    }
    Text {
        visible: false
        font.bold: true
        text: "\u25e2\u25e3\u2605\u2606\u2191\u2212\u00b1\u2193"
        Component.onCompleted: font.pixelSize = 18
    }
    // main.qml reads this property; there is no menu bar on Android.
    readonly property var menuBar: null
    property bool browserOpen: false
    // Which part of the screen the library covers: 0 = all, 1 = left half, 2 = right half.
    property int browserSide: 0
    // Top button that opened the library ("BROWSE", "SOURCE", ...).
    property string browserMode: "BROWSE"

    // ---- PLAYER mode (UTILITY > PLAYER MODE): a music player over the whole window
    // (PlayerView); upright on Android. ----
    readonly property bool playerMode: AdvSettings.playerMode
    readonly property bool mobile: Qt.platform.os === "android" || Qt.platform.os === "ios"
    // Computer: tracks are analysed in the PREPARATION mode only. Phone and tablet: never while
    // paired with a computer (its analyses come with the sync), else at loading.
    Binding {
        property: "allowed"
        target: Mixxx.Analysis
        value: root.mobile ? !Mixxx.PcSync.paired : (AdvSettings.playerMode && AdvSettings.prepMode)
    }
    // Computer: the DJ mode only measures the loudness of a loaded track, and only with AUTO
    // GAIN on. (Without it new tracks and those of a stick played at the level of their file:
    // up to 10 dB apart, 2026-12-29.)
    Binding {
        property: "measureLevels"
        target: Mixxx.Analysis
        value: Qt.platform.os === "android" || Qt.platform.os === "ios" || AdvSettings.playerMode
                || AdvSettings.values.autoGain !== 0
    }
    Connections {
        // Computer (nothing happens on the phone): the list shows BPM and key of new results.
        function onResultsChanged() {
            Mixxx.PcSync.refreshAnalysis();
        }

        target: Mixxx.Analysis
    }
    // Computer: the DJ view is not drawn under the music player (the player can be
    // see-through there, Utility > Window > Transparency).
    readonly property bool djCovered: root.playerMode && playerLoader.visible && Qt.platform.os !== "android" && Qt.platform.os !== "ios"
    onPlayerModeChanged: {
        Mixxx.DeviceStatus.setPortrait(root.playerMode);
        if (Window.window && Window.window.setPlayerMode)
            Window.window.setPlayerMode(root.playerMode);
        // Back in the DJ mode: the library of the DJ screens closed, as before.
        // The player the first time: built in the background.
        if (root.playerMode && !root.playerWanted) {
            root.playerAsync = true;
            root.playerWanted = true;
        }
        if (!root.playerMode) {
            // The DJ view the first time: built in the background.
            if (!root.djWanted) {
                root.djAsync = true;
                root.djWanted = true;
            }
            browserIdle.stop();
            root.browserOpen = false;
        }
        // Each mode has its own sources.
        root.refreshSources();
        if (!root.playerMode)
            root.showSources(true);
        else if (root.chosenSource !== "" && browser.item && browser.item.library) {
            root.activeSourceRow = -1;
            root.applySource();
            browser.item.library.sourceTitle = root.chosenTitle;
            browser.item.library.resetBrowse();
        }
    }
    // Utility ("SHORTCUT") screen open.
    property bool utilityOpen: false
    property bool advancedOpen: false
    // Waveform zoom after the start (ADVANCED SETTINGS); changing it applies it at once.
    readonly property real zoomStartValue: AdvSettings.values.zoomStart
    onZoomStartValueChanged: {
        [pinchZoom1, pinchZoom2, pinchZoom3, pinchZoom4].forEach(p => p.value = zoomStartValue);
    }
    // Time display of both decks: remaining (true) or elapsed (false).
    property bool showRemain: true
    // Row below the waveforms: hotcues (false) or Beat FX presets (true).
    property bool fxPresetMode: false
    // Key display: classic notation (Am) or Camelot (8A).
    property bool keyCamelot: true
    // UTILITY > MATCHING KEYS (default on): keys in the lists that fit the master deck are green.
    property bool matchKeys: true
    Mixxx.ControlProxy { id: deckKey1; group: "[Channel1]"; key: "key" }
    Mixxx.ControlProxy { id: deckKey2; group: "[Channel2]"; key: "key" }
    Mixxx.ControlProxy { id: deckKey3; group: "[Channel3]"; key: "key" }
    Mixxx.ControlProxy { id: deckKey4; group: "[Channel4]"; key: "key" }
    // Current key of the master deck (with KEY SHIFT), Mixxx ChromaticKey 1..24; 0 = none.
    readonly property int matchKeyId: !matchKeys ? 0
            : (masterDeck >= 1 && masterDeck <= 4 ? Math.round([deckKey1, deckKey2, deckKey3, deckKey4][masterDeck - 1].value) : 0)
    // Screen layout (UTILITY): false = XDJ view (both waveforms stacked, a panel per
    // deck below), true = CDJ view (the screen is split in two halves, one per deck:
    // deck panel on top, the big waveform below, hotcues at the bottom).
    property bool cdjView: false
    // DECKS (UTILITY): 2 or 4 decks. With 4 the XDJ view stacks four waveforms and shows the
    // deck panels 2 x 2 (1 2 / 3 4); the CDJ view shows the decks in the four quarters.
    property bool fourDecks: false
    readonly property int deckCount: fourDecks ? 4 : 2
    // The engine always has four decks (CoreServices): the switch only changes the screen.
    onFourDecksChanged: {
        saveSetting("fourDecks", fourDecks ? "1" : "0");
        root.applyQuantizeBeat();
        root.applyAutoCue();
    }
    // Column of a deck on the screen: 1 = left (decks 1, 3), 2 = right (decks 2, 4).
    function deckSide(deck) {
        return (deck - 1) % 2 + 1;
    }
    // Beat match aid above the waveforms, CDJ view only (UTILITY): 0 = off, 1 = WAVEFORM of the
    // other deck, 2 = PHASE METER. The main waveform gets smaller by its height.
    property int beatMatchMode: 1
    readonly property int beatMatchEffective: cdjView ? beatMatchMode : 0
    // The row above the main waveform (bars, WAVEFORM / PHASE of the other deck or MASTER PLAYER)
    // exists in the CDJ view in every mode; OFF only shows the bars and the tag.
    readonly property real beatMatchHeight: cdjView ? Math.round(waveformHeight * (beatMatchMode === 1
            ? 0.5 : beatMatchMode === 2 ? 0.3 : 0.22)) : 0
    readonly property real beatMatchReserved: beatMatchHeight
    onBeatMatchModeChanged: saveSetting("beatMatchModeV2", beatMatchMode)
    onCdjViewChanged: saveSetting("cdjView", cdjView ? "1" : "0")
    // Quantize beat value shown on the decks (1/8, 1/4, 1/2, 1).
    property string quantizeBeat: "1"
    // AUTO CUE of both decks (UTILITY menu).
    property bool autoCue: false
    onAutoCueChanged: {
        saveSetting("autoCue", autoCue ? "1" : "0");
        applyAutoCue();
    }
    function applyAutoCue() {
        [autoCue1, autoCue2, autoCue3, autoCue4].forEach(p => p.value = root.autoCue ? 1 : 0);
    }
    // Settings that survive a restart (stored in the Mixxx config file).
    property bool settingsReady: false
    function saveSetting(key, value) {
        if (root.settingsReady)
            Mixxx.Config.setAndroidSetting(key, String(value));
    }
    onShowRemainChanged: saveSetting("showRemain", showRemain ? "1" : "0")
    onKeyCamelotChanged: saveSetting("keyCamelot", keyCamelot ? "1" : "0")
    onMatchKeysChanged: saveSetting("matchKeys", matchKeys ? "1" : "0")
    // Quantize beat value: grid steps per beat for the engine of both decks.
    function applyQuantizeBeat() {
        const steps = {"1/8": 8, "1/4": 4, "1/2": 2, "1": 1}[root.quantizeBeat] || 4;
        quantizeSteps1.value = steps;
        quantizeSteps2.value = steps;
        quantizeSteps3.value = steps;
        quantizeSteps4.value = steps;
    }
    Mixxx.ControlProxy { id: quantizeSteps1; group: "[Channel1]"; key: "quantize_subdivision" }
    Mixxx.ControlProxy { id: quantizeSteps2; group: "[Channel2]"; key: "quantize_subdivision" }
    Mixxx.ControlProxy { id: quantizeSteps3; group: "[Channel3]"; key: "quantize_subdivision" }
    Mixxx.ControlProxy { id: quantizeSteps4; group: "[Channel4]"; key: "quantize_subdivision" }
    onQuantizeBeatChanged: {
        saveSetting("quantizeBeat", quantizeBeat);
        applyQuantizeBeat();
    }
    Mixxx.ControlProxy {
        id: headSplitProxy

        group: "[Master]"
        key: "headSplit"

        onValueChanged: value => root.saveSetting("headSplit", value > 0 ? "1" : "0")
    }
    Mixxx.ControlProxy {
        id: monoMixdownProxy

        group: "[Master]"
        key: "mono_mixdown"

        onValueChanged: value => root.saveSetting("monoMixdown", value > 0 ? "1" : "0")
    }
    // MASTER (tempo reference): the deck that plays; with two playing decks the
    // one that is already master stays until it stops, then the other one
    // becomes master. A deck that is loaded while nothing plays becomes master.
    // BEAT SYNC on the controller makes a deck master as well (controller script).
    readonly property int masterDeck: masterDeckProxy.value
    function setMaster(deck) {
        masterDeckProxy.value = deck;
    }
    Mixxx.ControlProxy { id: masterDeckProxy; group: "[AndroidDJ]"; key: "master_deck" }
    // A deck that follows (SYNC on) takes the tempo of the MASTER deck: the
    // master is made the leader of the engine while the other deck has SYNC on.
    // PREPARATION with DUAL on the phone: SYNC is on for both decks, the engine chooses the leader.
    readonly property bool prepDual: !!playerLoader.item && playerLoader.item.prepDual
    // The engine switches SYNC on at its leader and never off again. So it is noted when SYNC is
    // only on for that (sync_helper): it goes off as soon as the deck is not needed as leader,
    // else the deck stayed in SYNC for good and followed the next MASTER.
    property bool syncUpdating: false
    function updateSyncLeader() {
        if (root.syncUpdating)
            return;
        root.runSyncLeader();
        // The engine answers with changes of its own (it chooses a leader): looked at once more.
        syncAgain.restart();
    }
    function runSyncLeader() {
        if (root.prepDual)
            return;
        root.syncUpdating = true;
        try {
            root.applySyncLeader();
        } finally {
            root.syncUpdating = false;
        }
    }
    Timer {
        id: syncAgain

        interval: 60
        onTriggered: root.runSyncLeader()
    }
    function applySyncLeader() {
        const master = root.masterDeck;
        if (master < 1 || master > root.deckCount)
            return;
        const helpers = [syncHelper1, syncHelper2, syncHelper3, syncHelper4];
        const leaders = [masterLeader1, masterLeader2, masterLeader3, masterLeader4];
        const syncs = [syncEnabled1, syncEnabled2, syncEnabled3, syncEnabled4];
        let otherSync = false;
        for (let d = 1; d <= root.deckCount; d++) {
            if (d === master)
                continue;
            if (leaders[d - 1].value > 0)
                leaders[d - 1].value = 0;
            if (helpers[d - 1].value > 0) {
                helpers[d - 1].value = 0;
                syncs[d - 1].value = 0;
            } else if (syncs[d - 1].value > 0) {
                otherSync = true;
            }
        }
        const masterLeader = leaders[master - 1];
        if (otherSync) {
            if (syncs[master - 1].value <= 0)
                helpers[master - 1].value = 1;
            if (syncs[master - 1].value <= 0 || masterLeader.value <= 0)
                masterLeader.value = 1;
        } else {
            if (masterLeader.value > 0)
                masterLeader.value = 0;
            if (helpers[master - 1].value > 0) {
                helpers[master - 1].value = 0;
                syncs[master - 1].value = 0;
            }
        }
    }
    Mixxx.ControlProxy { id: syncHelper1; group: "[AndroidDJ]"; key: "sync_helper1" }
    Mixxx.ControlProxy { id: syncHelper2; group: "[AndroidDJ]"; key: "sync_helper2" }
    Mixxx.ControlProxy { id: syncHelper3; group: "[AndroidDJ]"; key: "sync_helper3" }
    Mixxx.ControlProxy { id: syncHelper4; group: "[AndroidDJ]"; key: "sync_helper4" }
    // While a deck plays in the DJ mode the computer does not read its library again after every
    // loaded track (the screen stood still for about 0.4 s each time).
    Binding {
        property: "onAir"
        target: Mixxx.PcSync
        value: !AdvSettings.playerMode && [1, 2, 3, 4].some(d => root.deckPlaying(d))
    }
    onMasterDeckChanged: updateSyncLeader()
    Mixxx.ControlProxy { id: masterLeader1; group: "[Channel1]"; key: "sync_leader" }
    Mixxx.ControlProxy { id: masterLeader2; group: "[Channel2]"; key: "sync_leader" }
    Mixxx.ControlProxy { id: masterLeader3; group: "[Channel3]"; key: "sync_leader" }
    Mixxx.ControlProxy { id: masterLeader4; group: "[Channel4]"; key: "sync_leader" }
    Mixxx.ControlProxy { id: syncEnabled1; group: "[Channel1]"; key: "sync_enabled"; onValueChanged: root.updateSyncLeader() }
    Mixxx.ControlProxy { id: syncEnabled2; group: "[Channel2]"; key: "sync_enabled"; onValueChanged: root.updateSyncLeader() }
    Mixxx.ControlProxy { id: syncEnabled3; group: "[Channel3]"; key: "sync_enabled"; onValueChanged: root.updateSyncLeader() }
    Mixxx.ControlProxy { id: syncEnabled4; group: "[Channel4]"; key: "sync_enabled"; onValueChanged: root.updateSyncLeader() }
    function deckPlaying(deck) {
        return deck >= 1 && deck <= root.deckCount
                && [masterPlay1, masterPlay2, masterPlay3, masterPlay4][deck - 1].value > 0;
    }
    // MASTER like rekordbox: the first deck that gets a track is MASTER, loading further decks
    // never moves it. It moves only when the MASTER deck is not on air (see deckOnAir). An
    // emptied MASTER deck hands over to a playing deck, else to a loaded one.
    function deckLoaded(deck) {
        return deck >= 1 && deck <= root.deckCount
                && [masterLoaded1, masterLoaded2, masterLoaded3, masterLoaded4][deck - 1].value > 0;
    }
    function hasMaster() {
        return root.deckLoaded(root.masterDeck);
    }
    function firstDeck(test, except) {
        for (let d = 1; d <= root.deckCount; d++) {
            if (d !== except && test(d))
                return d;
        }
        return 0;
    }
    // Like rekordbox: a deck is "on air" while it plays with its channel fader open. The
    // MASTER stays while it is on air; when it is not (stopped or its fader cut), the MASTER
    // moves to a deck that is on air (the lowest number).
    function deckOnAir(deck) {
        return root.deckPlaying(deck)
                && [masterVolume1, masterVolume2, masterVolume3, masterVolume4][deck - 1].value > 0.01;
    }
    function masterPlayChanged(deck) {
        if (root.deckPlaying(deck) && !root.hasMaster()) {
            setMaster(deck);
            return;
        }
        root.updateOnAirMaster();
    }
    function updateOnAirMaster() {
        if (!root.hasMaster() || root.deckOnAir(root.masterDeck))
            return;
        const onAir = root.firstDeck(root.deckOnAir, root.masterDeck);
        if (onAir > 0)
            setMaster(onAir);
        else if (!root.deckPlaying(root.masterDeck)) {
            // nothing on air: a deck that plays (fader closed) takes over from a stopped master
            const playing = root.firstDeck(root.deckPlaying, root.masterDeck);
            if (playing > 0)
                setMaster(playing);
        }
    }
    function masterTrackLoaded(deck) {
        if (!root.hasMaster() || root.masterDeck === deck)
            setMaster(deck);
    }
    function masterTrackEjected(deck) {
        if (root.masterDeck !== deck)
            return;
        const next = root.firstDeck(root.deckPlaying, deck) || root.firstDeck(root.deckLoaded, deck);
        setMaster(next);
    }
    Mixxx.ControlProxy { id: masterVolume1; group: "[Channel1]"; key: "volume"; onValueChanged: root.updateOnAirMaster() }
    Mixxx.ControlProxy { id: masterVolume2; group: "[Channel2]"; key: "volume"; onValueChanged: root.updateOnAirMaster() }
    Mixxx.ControlProxy { id: masterVolume3; group: "[Channel3]"; key: "volume"; onValueChanged: root.updateOnAirMaster() }
    Mixxx.ControlProxy { id: masterVolume4; group: "[Channel4]"; key: "volume"; onValueChanged: root.updateOnAirMaster() }
    Mixxx.ControlProxy { id: masterPlay1; group: "[Channel1]"; key: "play"; onValueChanged: root.masterPlayChanged(1) }
    Mixxx.ControlProxy { id: masterPlay2; group: "[Channel2]"; key: "play"; onValueChanged: root.masterPlayChanged(2) }
    Mixxx.ControlProxy { id: masterPlay3; group: "[Channel3]"; key: "play"; onValueChanged: root.masterPlayChanged(3) }
    Mixxx.ControlProxy { id: masterPlay4; group: "[Channel4]"; key: "play"; onValueChanged: root.masterPlayChanged(4) }
    Mixxx.ControlProxy { id: masterLoaded1; group: "[Channel1]"; key: "track_loaded"; onValueChanged: value => value > 0 ? root.masterTrackLoaded(1) : root.masterTrackEjected(1) }
    Mixxx.ControlProxy { id: masterLoaded2; group: "[Channel2]"; key: "track_loaded"; onValueChanged: value => value > 0 ? root.masterTrackLoaded(2) : root.masterTrackEjected(2) }
    Mixxx.ControlProxy { id: masterLoaded3; group: "[Channel3]"; key: "track_loaded"; onValueChanged: value => value > 0 ? root.masterTrackLoaded(3) : root.masterTrackEjected(3) }
    Mixxx.ControlProxy { id: masterLoaded4; group: "[Channel4]"; key: "track_loaded"; onValueChanged: value => value > 0 ? root.masterTrackLoaded(4) : root.masterTrackEjected(4) }
    // The output level that reaches the controller is fixed at 0 dB (master gain 1).
    Mixxx.ControlProxy { id: masterGainProxy; group: "[Master]"; key: "gain" }
    // Phone as a music player without a mixer: as loud as other players (EnginePregain).
    // Both decks together (PREPARATION, DUAL): the limiter of the main output takes the peaks.
    Mixxx.ControlProxy { id: playerLevelProxy; group: "[ReplayGain]"; key: "PlayerLevel" }
    Binding {
        property: "value"
        target: playerLevelProxy
        // Only once the control is there: started in the PLAYER mode the value was set before
        // and lost, everything played 6 dB and more too quiet until a change of the mode.
        when: playerLevelProxy.initialized
        value: root.mobile && root.playerMode && !Mixxx.DeviceStatus.controllerConnected ? 1 : 0
    }
    // Phone as a music player without a mixer: the mixer of the DJ mode (trims, EQs, filters,
    // crossfader) stays where the controller left it, and a track played quieter (a trim turned
    // down, an EQ cut) until the app started anew. Without a controller: all neutral. A controller
    // that comes back reports its positions itself (position query of its script).
    readonly property bool playerWithoutMixer: root.mobile && root.playerMode && !Mixxx.DeviceStatus.controllerConnected
    onPlayerWithoutMixerChanged: {
        if (playerWithoutMixer)
            neutralMixerTimer.restart();
        Mixxx.DeviceStatus.setFineVolume(playerWithoutMixer);
    }
    // The volume keys of the phone in the music player: smaller steps than those of Android
    // (FineVolume.java). "volume", what the app plays quieter in dB, where the bar stands
    // (0 - 1, -1: no bar).
    Mixxx.ControlProxy { id: playerVolumeProxy; group: "[ReplayGain]"; key: "PlayerVolume" }
    Connections {
        function onMediaCommand(command, value) {
            if (!command.startsWith("volume\n"))
                return;
            const parts = command.split("\n");
            playerVolumeProxy.value = Math.pow(10, -Math.max(0, Number(parts[1])) / 20);
            const level = Number(parts[2]);
            if (level < 0)
                return;
            volumeBar.level = Math.min(1, level);
            volumeBar.shown = true;
            volumeBarTimer.restart();
        }

        target: Mixxx.DeviceStatus
    }
    Timer {
        id: volumeBarTimer

        interval: 1400
        onTriggered: volumeBar.shown = false
    }
    Rectangle {
        id: volumeBar

        property real level: 0
        property bool shown: false

        anchors.horizontalCenter: parent.horizontalCenter
        color: "#e6202026"
        height: 52
        opacity: shown ? 1 : 0
        radius: 26
        visible: opacity > 0
        width: Math.min(root.width * 0.8, 340)
        y: Math.round(root.height * 0.09)
        z: 20000

        Behavior on opacity { NumberAnimation { duration: 150 } }

        DJ.PlayerIcon {
            id: volumeBarIcon

            anchors.left: parent.left
            anchors.leftMargin: 18
            anchors.verticalCenter: parent.verticalCenter
            color: "#ffffff"
            height: 22
            level: volumeBar.level <= 0 ? 0 : (volumeBar.level < 0.34 ? 1 : (volumeBar.level < 0.67 ? 2 : 3))
            name: "volume"
            width: 22
        }
        Rectangle {
            anchors.left: volumeBarIcon.right
            anchors.leftMargin: 14
            anchors.right: volumeBarText.left
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            color: "#40ffffff"
            height: 5
            radius: 2.5

            Rectangle {
                color: "#ff7a1a"
                height: parent.height
                radius: 2.5
                width: parent.width * volumeBar.level
            }
        }
        Text {
            id: volumeBarText

            anchors.right: parent.right
            anchors.rightMargin: 18
            anchors.verticalCenter: parent.verticalCenter
            color: "#ffffff"
            font.pixelSize: 15
            horizontalAlignment: Text.AlignRight
            text: Math.round(volumeBar.level * 100)
            width: 30
        }
    }
    Timer {
        id: neutralMixerTimer

        interval: 300
        onTriggered: {
            const before = [];
            for (let i = 0; i < neutralMixer.count; ++i) {
                const p = neutralMixer.objectAt(i);
                if (!p)
                    continue;
                if (Math.abs(p.value - p.neutral) > 0.001)
                    before.push(p.group + "," + p.key + "=" + p.value.toFixed(3));
                p.value = p.neutral;
            }
            console.warn("FLXXX3 player without mixer: mixer neutral; changed:", before.length ? before.join(" ") : "nothing",
                    "| AUTO GAIN", autoGainCheck.value, "player level", playerLevelProxy.value);
        }
    }
    Mixxx.ControlProxy { id: autoGainCheck; group: "[ReplayGain]"; key: "ReplayGainEnabled" }
    Instantiator {
        id: neutralMixer

        model: {
            const list = [{ g: "[Master]", k: "crossfader", v: 0 }];
            for (let n = 1; n <= 4; ++n) {
                const ch = "[Channel" + n + "]";
                list.push({ g: ch, k: "pregain", v: 1 });
                list.push({ g: "[EqualizerRack1_" + ch + "_Effect1]", k: "parameter1", v: 1 });
                list.push({ g: "[EqualizerRack1_" + ch + "_Effect1]", k: "parameter2", v: 1 });
                list.push({ g: "[EqualizerRack1_" + ch + "_Effect1]", k: "parameter3", v: 1 });
                list.push({ g: "[QuickEffectRack1_" + ch + "]", k: "super1", v: 0.5 });
            }
            return list;
        }
        delegate: Mixxx.ControlProxy {
            required property var modelData
            readonly property real neutral: modelData.v

            group: modelData.g
            key: modelData.k
        }
    }
    Mixxx.ControlProxy { id: colorFxStart; group: "[AndroidDJ]"; key: "color_fx" }
    Mixxx.ControlProxy { id: colorFxOnStart; group: "[AndroidDJ]"; key: "color_fx_on" }
    Mixxx.ControlProxy { id: eqModeProxy; group: "[AndroidDJ]"; key: "eq_mode" }
    // Screen brightness: 0 NIGHT (dim), 1 NORMAL (system setting), 2 OUTDOOR (brightest).
    Mixxx.ControlProxy { id: brightnessProxy; group: "[AndroidDJ]"; key: "brightness" }
    function applyBrightness() {
        const level = Math.round(brightnessProxy.value);
        Mixxx.DeviceStatus.setScreenBrightness(level === 2 ? 1.0 : -1.0);
    }
    Connections {
        function onValueChanged() {
            Mixxx.Config.setAndroidSetting("brightness", String(Math.round(brightnessProxy.value)));
            root.applyBrightness();
        }

        target: brightnessProxy
    }
    Component.onCompleted: {
        root.refreshSources();
        // Start mode: the controller is already there.
        if (Mixxx.DeviceStatus.controllerConnected)
            root.applyStartMode(true);
        else
            root.applyStartMode(false, true);
        // PLAYER mode: upright on Android (the activity already starts so, see MainActivity).
        Mixxx.DeviceStatus.setPortrait(root.playerMode);
        Mixxx.DeviceStatus.setFineVolume(root.playerWithoutMixer);
        // Computer: the music player in a normal window, the DJ view full screen (main.qml).
        if (Window.window && Window.window.setPlayerMode)
            Window.window.setPlayerMode(root.playerMode);
        // Computer: starts the phone sync server if it is switched on (ADVANCED SETTINGS > SYNC).
        if (Mixxx.PcSync.serverAvailable && Mixxx.PcSync.serverEnabled)
            console.info("FLXXX3: phone sync ready:", Mixxx.PcSync.serverRunning);
        masterGainProxy.value = Math.pow(10, -(AdvSettings.values.headroom || 0) / 20);
        // Color FX off at every start, also when the DJ view is not built (start in the player):
        // otherwise the quick effect of the decks stays on with what the last session left
        // in it (e.g. the beat sweep filter, heard as a filter opening and closing).
        const savedColorFx = parseInt(Mixxx.Config.androidSetting("colorFx", "5"));
        if (!isNaN(savedColorFx) && savedColorFx >= 0 && savedColorFx <= 5)
            colorFxStart.value = savedColorFx;
        colorFxOnStart.value = 0;
        // Each deck zooms on its own (without this both waveforms use the zoom of deck 1).
        Mixxx.Config.waveformZoomSynchronization = false;
        // Waveform zoom: only when ADVANCED SETTINGS changed it from the factory value (otherwise the
        // zoom of the last session stays).
        if (AdvSettings.values.zoomStart !== AdvSettings.definition("zoomStart").def) {
            [pinchZoom1, pinchZoom2, pinchZoom3, pinchZoom4].forEach(p => p.value = AdvSettings.values.zoomStart);
        }
        const savedBrightness = parseInt(Mixxx.Config.androidSetting("brightness", "1"));
        brightnessProxy.value = isNaN(savedBrightness) ? 1 : savedBrightness;
        root.applyBrightness();
        Mixxx.DeviceStatus.lockScreen();
        // Mixer: ISO (kill at the end stop) is the default, EQ is saved.
        eqModeProxy.value = Mixxx.Config.androidSetting("eqMode", "0") === "1" ? 1 : 0;
        // 3BAND is the default look: once, a look saved earlier (e.g. RGB) is replaced.
        if (Mixxx.Config.androidSetting("waveformDefault3band", "0") !== "1") {
            Mixxx.Config.waveformType = Mixxx.WaveformDisplay.Type.Filtered;
            Mixxx.Config.setAndroidSetting("waveformDefault3band", "1");
        }
        root.showRemain = Mixxx.Config.androidSetting("showRemain", "1") === "1";
        root.keyCamelot = Mixxx.Config.androidSetting("keyCamelot", "1") === "1";
        root.matchKeys = Mixxx.Config.androidSetting("matchKeys", "1") === "1";
        root.cdjView = Mixxx.Config.androidSetting("cdjView", "0") === "1";
        root.fourDecks = Mixxx.Config.androidSetting("fourDecks", "0") === "1";
        root.beatMatchMode = parseInt(Mixxx.Config.androidSetting("beatMatchModeV2", "1"));
        root.quantizeBeat = Mixxx.Config.androidSetting("quantizeBeat", "1");
        root.autoCue = Mixxx.Config.androidSetting("autoCue", "0") === "1";
        root.applyQuantizeBeat();
        root.applyAutoCue();
        headSplitProxy.value = Mixxx.Config.androidSetting("headSplit", "0") === "1" ? 1 : 0;
        monoMixdownProxy.value = Mixxx.Config.androidSetting("monoMixdown", "0") === "1" ? 1 : 0;
        root.settingsReady = true;
    }
    Mixxx.ControlProxy { id: autoCue1; group: "[Channel1]"; key: "auto_cue" }
    Mixxx.ControlProxy { id: autoCue2; group: "[Channel2]"; key: "auto_cue" }
    Mixxx.ControlProxy { id: autoCue3; group: "[Channel3]"; key: "auto_cue" }
    Mixxx.ControlProxy { id: autoCue4; group: "[Channel4]"; key: "auto_cue" }

    // Activates a top-level entry of the library sidebar (0 = All..., 1 = Rekordbox).
    // The library activates row 1 (the sticks) itself when it is created.
    property int activeSourceRow: 1

    // ---- the sources of the DJ mode (SOURCE screen): every stick and the music folders can be
    // switched on and off; BROWSE, PLAYLIST and SEARCH show those that are on together. ----
    // Sticks that were switched off (their keys, also while they are not plugged in). A stick
    // that was never seen is on.
    property var sourcesOff: {
        try {
            const keys = JSON.parse(Mixxx.Config.androidSetting("sources_off", "[]"));
            return Array.isArray(keys) ? keys : [];
        } catch (e) {
            return [];
        }
    }
    property bool sourceFoldersOn: Mixxx.Config.androidSetting("source_folders", "0") === "1"
    // The sticks that are plugged in: { slot, id, key, title, path, on }.
    property var sourceSticks: []
    property var sourceFolders: []
    // The sources that are on, for the library (Library.sourceGroups).
    property var sourceGroups: []

    function toggleStick(key) {
        const off = root.sourcesOff.filter(k => k !== key);
        if (off.length === root.sourcesOff.length)
            off.push(key);
        root.sourcesOff = off;
        Mixxx.Config.setAndroidSetting("sources_off", JSON.stringify(off));
        root.refreshSources();
    }
    function toggleSourceFolders() {
        root.sourceFoldersOn = !root.sourceFoldersOn;
        Mixxx.Config.setAndroidSetting("source_folders", root.sourceFoldersOn ? "1" : "0");
        root.refreshSources();
    }
    // Reads the sticks and folders again and hands the active ones to the library.
    function refreshSources() {
        const sticks = [];
        Mixxx.DeviceStatus.slotIds.forEach((id, i) => {
            if (id === "")
                return;
            const info = Mixxx.DeviceStatus.stickInfo(i + 1);
            const path = String(info.path || "");
            sticks.push({
                slot: i + 1,
                id: id,
                key: String(info.key || id),
                title: info.label || "USB " + (i + 1),
                // Part of the path of its files: /<uuid>/ on Android (below /storage or
                // /mnt/media_rw), the drive (E:/) on Windows.
                path: path.startsWith("/") ? "/" + id + "/" : path,
                on: root.sourcesOff.indexOf(String(info.key || id)) < 0
            });
        });
        root.sourceSticks = sticks;
        const folders = Mixxx.Library.libraryDirectories();
        root.sourceFolders = folders;

        const groups = sticks.filter(s => s.on).map(s => ({ kind: "stick", id: s.id, title: s.title, tag: "USB " + s.slot, path: s.path }));
        if (root.sourceFoldersOn && folders.length > 0) {
            const name = path => path.substring(path.lastIndexOf("/") + 1) || path;
            groups.push({
                kind: "folders",
                title: "FOLDERS",
                tag: "FOLDER",
                path: "",
                folders: folders.map(f => {
                    const path = String(f.path);
                    // Two folders of the same name: with the folder above.
                    const twice = folders.filter(o => name(String(o.path)) === name(path)).length > 1;
                    return { path: path, title: twice ? path.split("/").slice(-2).join("/") : name(path) };
                })
            });
        }
        const changed = JSON.stringify(groups) !== JSON.stringify(root.sourceGroups);
        if (changed)
            root.sourceGroups = groups;
        Mixxx.Library.chooseSources(!root.playerMode, sticks.filter(s => !s.on).map(s => s.id), root.sourceFoldersOn);
        if (changed && !root.playerMode)
            root.showSources(false);
    }
    // all: also an open playlist is left.
    function showSources(all) {
        const lib = browser.item ? browser.item.library : null;
        if (!lib)
            return;
        const opened = lib.browse ? lib.browse.openedList : null;
        const gone = !!opened && !(opened.path && root.sourceGroups.some(g =>
            g.kind === "stick" ? g.id === opened.path[0] : opened.path[0] === "own" || g.folders.some(f => f.path === opened.path[0])));
        if (all || gone)
            root.activeSourceRow = -1;
        root.applySource();
        const title = root.sourceGroups.length === 1 ? root.sourceGroups[0].title
            : root.sourceGroups.length > 1 ? root.sourceGroups.length + " SOURCES" : "";
        if (all || gone || !opened) {
            lib.sourceTitle = title;
            lib.resetBrowse();
        } else {
            // The open playlist stays; ALL TRACKS goes back to this title.
            lib.browse.openedList = Object.assign({}, opened, { sourceTitle: title });
            if (lib.browse.allTracks)
                lib.sourceTitle = title;
        }
        // Nothing left to show.
        if (root.sourceGroups.length === 0 && root.browserOpen && ["BROWSE", "PLAYLIST", "SEARCH"].indexOf(root.browserMode) >= 0)
            root.browserMode = "SOURCE";
    }
    readonly property var stickIds: Mixxx.DeviceStatus.slotIds
    property string stickIdsSeen: ""
    onStickIdsChanged: {
        const ids = root.stickIds.join("|");
        if (ids === root.stickIdsSeen)
            return;
        root.stickIdsSeen = ids;
        root.refreshSources();
    }
    // ---- the source of the PLAYER mode: "" (none yet), "USB1", "USB2" or "TABLET" ----
    property string chosenSource: ""
    property string chosenTitle: ""

    // Sets the library to the source. DJ mode: the list of all active sources (row 1). PLAYER
    // mode: the sticks list limited to the files of one stick, or the own folders (row 0).
    function applySource() {
        const lib = browser.item ? browser.item.library : null;
        if (!lib)
            return;
        if (!root.playerMode) {
            // Only on a change: each one builds the list again.
            if (!lib.folderFilter || lib.folderFilter.length > 0)
                lib.folderFilter = [];
            lib.stickFilter = "";
            if (JSON.stringify(lib.sourceGroups) !== JSON.stringify(root.sourceGroups))
                lib.sourceGroups = root.sourceGroups;
            root.activateSource(1);
            return;
        }
        lib.sourceGroups = null;
        if (root.chosenSource === "")
            return;
        let folders = [];
        let stick = "TABLET";
        if (root.chosenSource === "TABLET") {
            root.activateSource(0);
        } else {
            const info = Mixxx.DeviceStatus.stickInfo(root.chosenSource === "USB1" ? 1 : 2);
            stick = info.present && info.id ? String(info.id) : "";
            root.activateSource(1);
            // Location filter: /<uuid>/ on Android (the files are below /storage or
            // /mnt/media_rw), the drive (E:/) on Windows.
            const path = String(info.path || "");
            folders = stick === "" ? [] : [path.startsWith("/") ? "/" + stick : path];
        }
        // Only on a change: a new filter starts the list at the top again.
        if (JSON.stringify(folders) !== JSON.stringify(lib.folderFilter))
            lib.folderFilter = folders;
        lib.stickFilter = stick;
    }
    // The library of the DJ view: in the PLAYER mode only built when a source of it is chosen
    // (a USB stick); the one library of the player does not need it.
    property bool browserWanted: root.djWanted
    property var pendingSource: null
    // A player without the one library (computer without rekordbox) shows the library of the
    // DJ view; given a moment at the start, as the one library is known only after reading.
    property bool browserGrace: false
    readonly property bool playerNeedsBrowser: root.browserGrace && !!playerLoader.item && !playerLoader.item.pcSource
    Timer {
        interval: 3000
        running: true
        onTriggered: root.browserGrace = true
    }
    function chooseSource(kind, title) {
        if (!browser.item) {
            // Built first, then chosen (onLoaded).
            root.pendingSource = { kind: kind, title: title };
            root.browserWanted = true;
            return;
        }
        root.chosenSource = kind;
        root.chosenTitle = title;
        root.browserMode = "BROWSE";
        const lib = browser.item ? browser.item.library : null;
        if (lib) {
            // A playlist on the screen: activate the source again, also when it is the same.
            if (lib.playlistOpen)
                root.activeSourceRow = -1;
            root.applySource();
            lib.mode = "BROWSE";
            lib.sourceTitle = title;
            lib.resetBrowse();
        }
        root.openBrowser(root.browserSide);
    }
    // The chosen stick was pulled out: no source any more.
    Connections {
        function onChanged() {
            if ((root.chosenSource === "USB1" && !Mixxx.DeviceStatus.stick1Present)
                    || (root.chosenSource === "USB2" && !Mixxx.DeviceStatus.stick2Present)) {
                root.chosenSource = "";
            }
        }

        target: Mixxx.DeviceStatus
    }
    // Screens that need a chosen source.
    function needsSource(name) {
        return root.sourceGroups.length === 0 && (name === "BROWSE" || name === "PLAYLIST" || name === "SEARCH");
    }

    function activateSource(row) {
        // Activating a source rebuilds the whole table: do it only when the
        // source changes.
        if (row === root.activeSourceRow) {
            return;
        }
        const lib = browser.item ? browser.item.library : null;
        if (lib && lib.sidebar) {
            lib.sidebar.activate(lib.sidebar.index(row, 0));
            root.activeSourceRow = row;
        }
    }
    // CDJ view: the side on which a library button opens the library. Both decks empty: left;
    // one deck loaded: the empty one; both loaded: the side that is not the MASTER.
    function autoBrowserSide() {
        const loaded1 = masterLoaded1.value > 0;
        const loaded2 = masterLoaded2.value > 0;
        if (loaded1 && !loaded2)
            return 2;
        if (!loaded1 && loaded2)
            return 1;
        if (loaded1 && loaded2 && root.masterDeck === 1)
            return 2;
        return 1;
    }
    // side: 0 / undefined = the whole screen, 1 / 2 = one half, chosen by a long press (CDJ view).
    function topButton(name, side) {
        root.advancedOpen = false;
        if (root.needsSource(name))
            name = "SOURCE";
        if (name === "UTILITY") {
            browserIdle.stop();
            root.browserOpen = false;
            root.utilityOpen = !root.utilityOpen;
            return;
        }
        root.utilityOpen = false;
        const wanted = root.cdjView && side ? side : 0;   // a tap: the whole screen; a long press: one half
        // The same button again closes the library, whichever side it is on (a long press chooses
        // the side and opens it again there).
        if (root.browserOpen && root.browserMode === name && !side) {
            browserIdle.stop();
            root.browserOpen = false;
            return;
        }
        root.browserMode = name;
        root.openBrowser(wanted);
        const lib = browser.item ? browser.item.library : null;
        if (lib) {
            lib.mode = name;
        }
        if (name === "PLAYLIST") {
            root.activateSource(1);
        } else if (name === "BROWSE" || name === "SEARCH") {
            root.applySource();
        }
    }
    // side: 0 = the whole screen, 1 / 2 = only the half of deck 1 / 2 (CDJ view).
    function openBrowser(side) {
        root.closingAfterLoad = false;
        // A deck number (LOAD of deck 3 / 4) stands for its side.
        root.browserSide = root.cdjView && side ? root.deckSide(side) : 0;
        root.utilityOpen = false;
        root.browserOpen = true;
        browserIdle.interval = Math.round(AdvSettings.values.menuIdleSec * 1000);
        browserIdle.restart();
    }
    // Turning the knob only keeps an already open library open.
    function keepBrowserOpen() {
        // After LOAD the library closes: a touch or a turn of the knob in that moment must
        // not keep it open again (it stayed open for the whole idle time).
        if (root.browserOpen && !root.closingAfterLoad) {
            browserIdle.interval = Math.round(AdvSettings.values.menuIdleSec * 1000);
            browserIdle.restart();
        }
    }
    // After LOAD the library only stays a moment (feedback), then the loaded
    // deck is visible. A longer delay was perceived as "loading takes long".
    property bool closingAfterLoad: false
    function closeBrowserSoon() {
        root.closingAfterLoad = true;
        browserIdle.interval = AdvSettings.values.afterLoadMs;
        browserIdle.restart();
    }

    // Upright (PLAYER mode on Android): from the width, not the height of the screen.
    readonly property real topHeight: Math.max(28, Math.round(Math.min(height, width) * 0.095))
    // Space below the top bar.
    readonly property real contentHeight: height - topHeight
    // CDJ view (like the CDJ-3000 screen): per deck one tall panel with the title on top,
    // the big waveform below it, then time / tempo / BPM and the overview.
    // The parts of the panel keep the size they have in the XDJ view.
    // 4 decks in the CDJ view: a deck has a quarter of the screen, its parts get smaller.
    readonly property real cdjScale: cdjView && fourDecks ? 0.55 : 1
    readonly property real cdjLayoutHeight: Math.round(height * 0.33 * cdjScale)
    readonly property real cdjPanelHeight: fourDecks
            ? Math.floor((contentHeight - hotcueHeight - 4 - 2) / 2)
            : contentHeight - hotcueHeight - 4
    // CDJ view: height of the block below the main waveform (TRACK, time, tempo, BPM, overview).
    // About 29 % of the width of a deck (the CDJ screen of the PDF is twice as wide as a deck here).
    readonly property real cdjLowerHeight: Math.round(width / 2 * 0.29 * cdjScale)
    // The rest of the panel is the main waveform with the beat match row and the loop strip.
    readonly property real cdjGap: cdjPanelHeight - Math.round(3.2 * Math.max(8, cdjLayoutHeight / 14)) - cdjLowerHeight
    // Strip under the main waveform for the loop size (CDJ view).
    // Sizes after page 2 of the layout (relative to the deck width).
    readonly property real cdjLoopStrip: Math.max(fourDecks ? 12 : 16, Math.round(width / 2 * 0.032 * cdjScale))
    // Height of the title row of the panel (same formula as DeckPanel).
    // Plus a little space so that the DECK number in the left column stays visible
    // above the side buttons.
    readonly property real cdjPad: cdjView && fourDecks ? 4 : 12
    readonly property real cdjTitleHeight: Math.round(3.2 * Math.max(8, cdjLayoutHeight / 14)) + cdjPad
    readonly property real hotcueHeight: cdjView
            ? Math.max(12, Math.round(contentHeight * 0.06))
            : Math.max(12, Math.round(height * 0.035))
    // Height of ONE waveform in the XDJ view; in the CDJ view half of the (side by side)
    // waveforms, so that the side buttons (two per edge) keep their size.
    // XDJ view with 4 decks: the hotcues stand above each deck panel (60 % high) and the
    // waveforms get less room, so that more of the deck panels is visible.
    readonly property bool xdjFour: fourDecks && !cdjView
    readonly property real xdjFourHotcueHeight: Math.max(8, Math.round(hotcueHeight * 0.6))
    readonly property real waveformHeight: cdjView
            ? Math.round((cdjGap - cdjPad) / 2)
            : Math.round(height * (xdjFour ? 0.2 : 0.27))
    // Where the main waveform of a deck lies in the waveform area (index 0..3). XDJ view: all
    // waveforms stacked over the full width (2 or 4 rows). CDJ view: deck 1 / 3 left, 2 / 4
    // right; with 4 decks decks 3 and 4 in the lower half (one deck panel further down).
    readonly property real xdjSlotHeight: waveformHeight * 2 / deckCount
    readonly property real cdjHalfWidth: Math.round(width / 2)
    function waveX(i) {
        return cdjView ? (i % 2) * (cdjHalfWidth + 1) : 0;
    }
    function waveY(i) {
        if (!cdjView)
            return i * xdjSlotHeight;
        return fourDecks && i >= 2 ? cdjPanelHeight + 2 : 0;
    }
    // CDJ view with 4 decks: one side button next to each deck (FILTER deck 1, Beat FX deck 2,
    // JOGWHEEL deck 3, BRIGHTNESS deck 4), as high as that deck's waveform. Otherwise two
    // buttons per edge on the upper waveforms.
    readonly property bool sideButtonPerDeck: cdjView && fourDecks
    readonly property real sideButtonHeight: sideButtonPerDeck ? waveformHeight * 2 : waveformHeight
    function hasLeftButton(i) {
        return i === 0 || (sideButtonPerDeck && i === 2);
    }
    function waveWidth() {
        return cdjView ? cdjHalfWidth - 1 : width;
    }
    // CDJ view: the WAVEFORM / PHASE row of a deck follows the MASTER deck (another deck if it
    // is the MASTER itself). With two decks: always the other deck.
    function beatMatchOther(deck) {
        if (deckCount === 2)
            return 3 - deck;
        if (masterDeck >= 1 && masterDeck <= 4 && masterDeck !== deck)
            return masterDeck;
        return deck % 2 === 1 ? deck + 1 : deck - 1;
    }
    // The panel of a deck (null while the DJ view is not built).
    function deckPanelAt(i) {
        return djView.item ? djView.item.deckPanelAt(i) : null;
    }

    Rectangle {
        opacity: root.djCovered ? 0 : 1
        anchors.fill: parent
        color: "#000000"
    }
    // Any touch keeps an open library / SOURCE screen open (passive handler).
    PointHandler {
        acceptedDevices: PointerDevice.TouchScreen

        onActiveChanged: root.keepBrowserOpen()
    }
    // BACK of the controller (DDJ-FLX10): closes the open menu, nothing else.
    Mixxx.ControlProxy {
        group: "[AndroidDJ]"
        key: "back"

        onValueChanged: value => {
            if (value <= 0)
                return;
            if (root.advancedOpen) {
                root.advancedOpen = false;
            } else if (root.utilityOpen) {
                root.utilityOpen = false;
            } else if (root.browserOpen) {
                browserIdle.stop();
                root.closingAfterLoad = false;
                root.browserOpen = false;
            }
        }
    }
    // The stream output (Windows) only runs in the DJ mode, not in the music player.
    Binding {
        property: "active"
        target: Mixxx.StreamOutput
        value: !root.playerMode
    }
    // Computer keyboard: ESC closes ADVANCED SETTINGS, UTILITY or the library (like BACK);
    // an open popup closes itself first.
    Shortcut {
        enabled: !root.playerMode && (root.advancedOpen || root.utilityOpen || root.browserOpen)
            && !(Overlay.overlay && Overlay.overlay.visibleChildren.length > 0)
        sequence: "Esc"
        onActivated: {
            if (root.advancedOpen) {
                root.advancedOpen = false;
            } else if (root.utilityOpen) {
                root.utilityOpen = false;
            } else if (root.browserOpen) {
                browserIdle.stop();
                root.closingAfterLoad = false;
                root.browserOpen = false;
            }
        }
    }
    // The controller's BROWSE knob (rotate/press) and the LOAD buttons.
    Mixxx.ControlProxy {
        group: "[Library]"
        key: "MoveVertical"

        // Library closed: turning the BROWSE knob zooms the waveforms of both
        // decks (clockwise = zoom in), like on the XDJ-RX3. Library open: it
        // scrolls the list.
        onValueChanged: {
            if (root.browserOpen) {
                root.keepBrowserOpen();
            } else if (value !== 0) {
                // All shown decks zoom (four decks: all four, whichever knob turns). CDJ view,
                // SHIFT of a deck held: only the decks on that side (left 1 / 3, right 2 / 4).
                const only = root.cdjView ? shiftDeck.value : 0;
                const zoomIn = value > 0;
                if (only !== 2) {
                    (zoomIn ? zoomIn1 : zoomOut1).trigger();
                    if (root.fourDecks)
                        (zoomIn ? zoomIn3 : zoomOut3).trigger();
                }
                if (only !== 1) {
                    (zoomIn ? zoomIn2 : zoomOut2).trigger();
                    if (root.fourDecks)
                        (zoomIn ? zoomIn4 : zoomOut4).trigger();
                }
            }
        }
    }
    // Which SHIFT button of the controller is held: 0 = none, 1 = deck 1, 2 = deck 2.
    Mixxx.ControlProxy { id: shiftDeck; group: "[AndroidDJ]"; key: "shift_deck" }
    // DDJ-FLX10 with 4 decks: which deck each side controls (DECK 1/3, 2/4).
    Mixxx.ControlProxy { id: deckLeft; group: "[AndroidDJ]"; key: "deck_left" }
    Mixxx.ControlProxy { id: deckRight; group: "[AndroidDJ]"; key: "deck_right" }
    Mixxx.ControlProxy { id: zoomIn1; group: "[Channel1]"; key: "waveform_zoom_down" }
    Mixxx.ControlProxy { id: zoomOut1; group: "[Channel1]"; key: "waveform_zoom_up" }
    Mixxx.ControlProxy { id: zoomIn2; group: "[Channel2]"; key: "waveform_zoom_down" }
    Mixxx.ControlProxy { id: zoomOut2; group: "[Channel2]"; key: "waveform_zoom_up" }
    Mixxx.ControlProxy { id: zoomIn3; group: "[Channel3]"; key: "waveform_zoom_down" }
    Mixxx.ControlProxy { id: zoomOut3; group: "[Channel3]"; key: "waveform_zoom_up" }
    Mixxx.ControlProxy { id: zoomIn4; group: "[Channel4]"; key: "waveform_zoom_down" }
    Mixxx.ControlProxy { id: zoomOut4; group: "[Channel4]"; key: "waveform_zoom_up" }
    Mixxx.ControlProxy {
        group: "[Library]"
        key: "MoveFocusForward"

        // Pressing the knob toggles the library overlay; on SOURCE it switches the chosen source
        // on or off.
        onValueChanged: {
            if (value > 0) {
                if (root.browserOpen && root.browserMode === "SOURCE") {
                    browserIdle.restart();
                    sourceScreen.toggleSelected();
                } else if (root.browserOpen) {
                    browserIdle.stop();
                    root.browserOpen = false;
                } else if (root.needsSource("BROWSE")) {
                    root.browserMode = "SOURCE";
                    root.openBrowser();
                } else {
                    root.browserMode = "BROWSE";
                    root.openBrowser();
                    const lib = browser.item ? browser.item.library : null;
                    if (lib) {
                        lib.mode = "BROWSE";
                        root.applySource();
                    }
                }
            }
        }
    }
    // FLX4: SHIFT + pressing the BROWSE knob opens SOURCE (again: closes it); turning the knob
    // there chooses a stick or the folders, pressing it switches them on or off.
    Mixxx.ControlProxy {
        group: "[Library]"
        key: "MoveFocusBackward"

        onValueChanged: {
            if (value <= 0)
                return;
            if (root.browserOpen && root.browserMode === "SOURCE") {
                browserIdle.stop();
                root.browserOpen = false;
            } else {
                root.topButton("SOURCE");
            }
        }
    }
    Mixxx.ControlProxy {
        group: "[Library]"
        key: "MoveVertical"

        onValueChanged: {
            if (value !== 0 && root.browserOpen && root.browserMode === "SOURCE")
                sourceScreen.step(value > 0 ? 1 : -1);
        }
    }
    // LOAD of a deck: library open = it loads (the library closes soon after); library closed in
    // the CDJ view = the library opens on the side of that deck only. The DDJ-FLX10 has no
    // BROWSE knob in the middle but one per side: there LOAD also opens the whole library in
    // the XDJ view.
    readonly property bool loadOpensLibrary: Mixxx.DeviceStatus.controllerConnected &&
        Mixxx.DeviceStatus.controllerName.indexOf("FLX10") >= 0
    // Time at which a load closed the library: a LOAD that arrives late (the load itself holds
    // the interface for a moment) must not open it again right away.
    property double closedByLoadAt: 0
    function loadPressed(deck) {
        if (!root.browserOpen && Date.now() - root.closedByLoadAt < 800)
            return;
        // DDJ-FLX10: pressing a BROWSE knob is LOAD; on SOURCE it switches the source.
        if (root.loadOpensLibrary && root.browserOpen && root.browserMode === "SOURCE") {
            browserIdle.restart();
            sourceScreen.toggleSelected();
            return;
        }
        if (root.browserOpen) {
            root.closeBrowserSoon();
        } else if ((root.cdjView || root.loadOpensLibrary) && root.needsSource("BROWSE")) {
            root.browserMode = "SOURCE";
            root.openBrowser(root.cdjView ? deck : undefined);
        } else if (root.cdjView || root.loadOpensLibrary) {
            root.browserMode = "BROWSE";
            root.openBrowser(root.cdjView ? deck : undefined);
            const lib = browser.item ? browser.item.library : null;
            if (lib) {
                lib.mode = "BROWSE";
                root.applySource();
            }
        }
    }
    Mixxx.ControlProxy {
        group: "[Channel1]"
        key: "LoadSelectedTrack"

        onValueChanged: if (value > 0) root.loadPressed(1)
    }
    Mixxx.ControlProxy {
        group: "[Channel2]"
        key: "LoadSelectedTrack"

        onValueChanged: if (value > 0) root.loadPressed(2)
    }
    Mixxx.ControlProxy {
        group: "[Channel3]"
        key: "LoadSelectedTrack"

        onValueChanged: if (value > 0 && root.fourDecks) root.loadPressed(3)
    }
    Mixxx.ControlProxy {
        group: "[Channel4]"
        key: "LoadSelectedTrack"

        onValueChanged: if (value > 0 && root.fourDecks) root.loadPressed(4)
    }
    // Any load from a list of the library (LOAD on the controller, LOAD TO DECK in the track
    // menu) closes the library a moment later. The lists report it themselves: the LOAD control
    // and the trackLoading signal of the deck did not always arrive here.
    Connections {
        function onTrackLoadRequested(group) {
            if (root.browserOpen && root.browserMode !== "SOURCE")
                root.closeBrowserSoon();
        }

        target: AdvSettings
    }
    Timer {
        id: browserIdle

        interval: 20000
        onTriggered: {
            if (root.closingAfterLoad)
                root.closedByLoadAt = Date.now();
            root.closingAfterLoad = false;
            root.browserOpen = false;
        }
    }
    // Width of the side buttons at the left and right edge of the waveforms.
    readonly property real sideButtonWidth: 48
    // CDJ view: the panel that is open over each waveform ("" / "LOOP" / "KEY" / "JUMP") and the
    // INFO of a track. A panel closes itself after a few seconds without touches.
    property string popup1: ""
    property string popup2: ""
    property string popup3: ""
    property string popup4: ""
    property int infoDeck: 0
    function popupOf(deck) {
        return [root.popup1, root.popup2, root.popup3, root.popup4][deck - 1] || "";
    }
    function togglePopup(deck, kind) {
        const next = root.popupOf(deck) === kind ? "" : kind;
        if (deck === 1)
            root.popup1 = next;
        else if (deck === 2)
            root.popup2 = next;
        else if (deck === 3)
            root.popup3 = next;
        else
            root.popup4 = next;
        popupTimer.restart();
    }
    function popupActivity(deck) {
        popupTimer.restart();
    }
    // PLAY / PAUSE (button or controller) closes the windows of the side buttons: FILTER, Beat FX,
    // JOGWHEEL, BRIGHTNESS.
    function closeSideWindows() {
        if (djView.item)
            djView.item.closeSideWindows();
    }
    Mixxx.ControlProxy { group: "[Channel1]"; key: "play"; onValueChanged: root.closeSideWindows() }
    Mixxx.ControlProxy { group: "[Channel2]"; key: "play"; onValueChanged: root.closeSideWindows() }
    Mixxx.ControlProxy { group: "[Channel3]"; key: "play"; onValueChanged: root.closeSideWindows() }
    Mixxx.ControlProxy { group: "[Channel4]"; key: "play"; onValueChanged: root.closeSideWindows() }
    // Every other action on the controller (button, fader, knob, jog) closes them, too.
    Mixxx.ControlProxy { group: "[AndroidDJ]"; key: "controller_activity"; onValueChanged: root.closeSideWindows() }
    Timer {
        id: popupTimer

        interval: Math.max(5000, Math.round(AdvSettings.values.windowCloseSec * 1000) * 2)
        onTriggered: {
            root.popup1 = "";
            root.popup2 = "";
            root.popup3 = "";
            root.popup4 = "";
        }
    }
    // A deck whose waveform lies behind the library or a menu is not drawn at all: hidden
    // waveforms still cost GUI time (scene graph sync), which made the library lag.
    function waveCovered(deckIndex) {
        // PLAYER mode: the player covers everything.
        if (root.playerMode || root.utilityOpen || root.advancedOpen)
            return true;
        return root.browserOpen && (root.browserSide === 0 || root.browserSide === root.deckSide(deckIndex + 1));
    }
    // Nothing under the library, SOURCE, UTILITY or ADVANCED SETTINGS reacts to touches (the
    // tap handlers below got them through the screen in front). side: 1 = left half, 2 = right
    // half; the library of the CDJ view may cover only one half.
    function sideCovered(side) {
        return root.playerMode || root.utilityOpen || root.advancedOpen
                || (root.browserOpen && (root.browserSide === 0 || root.browserSide === side));
    }
    // The waveform zoom of each deck (two fingers on a waveform, ADVANCED SETTINGS).
    Mixxx.ControlProxy { id: pinchZoom1; group: "[Channel1]"; key: "waveform_zoom" }
    Mixxx.ControlProxy { id: pinchZoom2; group: "[Channel2]"; key: "waveform_zoom" }
    Mixxx.ControlProxy { id: pinchZoom3; group: "[Channel3]"; key: "waveform_zoom" }
    Mixxx.ControlProxy { id: pinchZoom4; group: "[Channel4]"; key: "waveform_zoom" }

    // ---- the DJ view: built only when it is needed ----
    // Started in the PLAYER mode: the DJ view (decks, waveforms, mixer panels, UTILITY,
    // ADVANCED SETTINGS) is built the first time the DJ mode is chosen, not at the start. Once
    // built it stays (switching back and forth is quick then).
    property bool djWanted: !AdvSettings.playerMode
    // Built in the background when it comes later (a running bar shows it).
    property bool djAsync: false
    Loader {
        id: djView

        active: root.djWanted
        anchors.fill: parent
        asynchronous: root.djAsync
        // UTILITY and ADVANCED SETTINGS lie over the library screens of the DJ view.
        z: root.utilityOpen || root.advancedOpen ? 31 : 0

        onLoaded: console.warn("FLXXX3 start: DJ view built")

        source: "DJView.qml"
    }
    // Switching to the DJ mode the first time: a running bar while the DJ view is built.
    Rectangle {
        color: "#101014"
        visible: !root.playerMode && djView.status !== Loader.Ready
        anchors.fill: parent
        z: 40

        Text {
            id: djLoadingText

            anchors.centerIn: parent
            color: "#c8c8d0"
            font.pixelSize: Math.max(14, Math.round(Math.min(root.width, root.height) * 0.03))
            text: "Loading the DJ view …"
        }
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: djLoadingText.bottom
            anchors.topMargin: djLoadingText.font.pixelSize
            clip: true
            color: Qt.rgba(1, 1, 1, 0.1)
            height: 3
            radius: 1.5
            width: Math.round(root.width * 0.3)

            Rectangle {
                id: djLoadingBar

                color: "#ff7a1a"
                height: parent.height
                radius: 1.5
                width: parent.width * 0.3

                SequentialAnimation on x {
                    loops: Animation.Infinite
                    running: djLoadingBar.parent.parent.visible

                    NumberAnimation {
                        duration: 900
                        easing.type: Easing.InOutQuad
                        from: -djLoadingBar.width
                        to: djLoadingBar.parent.width
                    }
                }
            }
        }
    }
    // Library overlay, created only while it is open.
    // SOURCE screen: devices and own music folders.
    DJ.SourceScreen {
        opacity: root.djCovered ? 0 : 1
        id: sourceScreen

        visible: root.browserOpen && root.browserMode === "SOURCE" && !root.playerMode
        // Above the side buttons (z 20) of the waveforms.
        z: 30

        // CDJ view: only on the side that was chosen for the library, like the library itself.
        anchors {
            bottom: parent.bottom
            left: root.browserSide === 2 ? parent.horizontalCenter : parent.left
            right: root.browserSide === 1 ? parent.horizontalCenter : parent.right
            top: parent.top
            topMargin: root.topHeight
        }

        folders: root.sourceFolders
        foldersOn: root.sourceFoldersOn
        sticks: root.sourceSticks
        onFoldersChangedByUser: root.refreshSources()
        onFoldersToggled: root.toggleSourceFolders()
        onStickToggled: key => root.toggleStick(key)
    }
    Loader {
        opacity: root.djCovered ? 0 : 1
        id: browser

        // Created right away (asynchronously) so that the first turn of the
        // controller's BROWSE knob does not wait for the library to be built. PLAYER mode: only
        // when a source of it is wanted (USB stick).
        active: root.browserWanted || root.djWanted || root.playerNeedsBrowser
        asynchronous: true
        visible: root.browserOpen && root.browserMode !== "SOURCE" && !root.playerMode
        // Above the side buttons (z 20) of the waveforms.
        z: 30

        // Like the XDJ-RX3 browse screen: fills everything below the top bar. In the CDJ view
        // LOAD of a deck opens it on that deck's half only.
        anchors {
            bottom: parent.bottom
            left: root.browserSide === 2 ? parent.horizontalCenter : parent.left
            right: root.browserSide === 1 ? parent.horizontalCenter : parent.right
            top: parent.top
            topMargin: root.topHeight
        }

        onLoaded: {
            console.warn("FLXXX3 start: library of the DJ view built");
            if (root.pendingSource) {
                const p = root.pendingSource;
                root.pendingSource = null;
                root.chooseSource(p.kind, p.title);
            } else if (!root.playerMode) {
                root.showSources(true);
            }
        }
        source: "BrowserPanel.qml"
    }

    // PLAYER mode: the music player over everything (also over the top bar). Built only when
    // it is needed (started in the DJ mode: the first time the PLAYER mode is chosen).
    property bool playerWanted: AdvSettings.playerMode
    property bool playerAsync: false
    Loader {
        id: playerLoader

        active: root.playerWanted
        anchors.fill: parent
        asynchronous: root.playerAsync
        // The one library (music folders + rekordbox) does not need the library of the DJ view;
        // a USB stick or the own folders as source do.
        visible: root.playerMode && !!item && (!!browser.item || item.pcSource)
        z: 500

        onVisibleChanged: if (visible) console.warn("FLXXX3 start: player shown")

        // Given as a file: as a type here it was compiled at every start, also in the DJ mode.
        Component.onCompleted: setSource("PlayerView.qml", { host: root, lib: null, prep: AdvSettings.prepMode })
        onLoaded: {
            item.lib = Qt.binding(() => browser.item ? browser.item.library : null);
            item.prep = Qt.binding(() => AdvSettings.prepMode);
            console.warn("FLXXX3 start: player built");
        }
    }
    // Switching to the PLAYER mode the first time: a running bar while the player is built.
    Rectangle {
        color: "#000000"
        visible: root.playerMode && !playerLoader.visible
        anchors.fill: parent
        z: 499

        Rectangle {
            anchors.centerIn: parent
            clip: true
            color: Qt.rgba(1, 1, 1, 0.1)
            height: 3
            radius: 1.5
            width: Math.round(root.width * 0.3)

            Rectangle {
                id: playerLoadingBar

                color: "#ff7a1a"
                height: parent.height
                radius: 1.5
                width: parent.width * 0.3

                SequentialAnimation on x {
                    loops: Animation.Infinite
                    running: playerLoadingBar.parent.parent.visible

                    NumberAnimation {
                        duration: 900
                        easing.type: Easing.InOutQuad
                        from: -playerLoadingBar.width
                        to: playerLoadingBar.parent.width
                    }
                }
            }
        }
    }

    // While a dialog, menu or picker is open (all of them live in the overlay), nothing below
    // reacts: no click, tap, long press, wheel or hover. Catches what a popup lets through.
    // It stays a moment after the popup closed: the second click of a double click next to a
    // menu must not start the song below.
    MouseArea {
        readonly property bool popupOpen: Overlay.overlay !== null && Overlay.overlay.visibleChildren.length > 0

        acceptedButtons: Qt.AllButtons
        anchors.fill: parent
        hoverEnabled: true
        preventStealing: true
        visible: popupOpen || popupAfter.running
        z: 100000

        onPopupOpenChanged: {
            if (!popupOpen)
                popupAfter.restart();
        }
        onWheel: wheel => wheel.accepted = true

        Timer {
            id: popupAfter

            interval: Qt.styleHints.mouseDoubleClickInterval + 100
        }
    }

    // ---- Start screen: shown until the app is really ready ----
    // Ready = at least 2 s, the controller found (or 6 s over), the first effect
    // loaded. There is no artificial waiting beyond that.
    property bool appReady: false
    // Start screen: the logo also fits on an upright phone screen (PLAYER mode).
    readonly property int splashLogoSize: Math.round(Math.min(root.height * 0.14, root.width * 0.15))
    property int startupElapsed: 0
    // ---- start mode (player settings > Start): DJ view or music player, chosen separately
    // for a start with and without a DJ controller ("dj", "player", "last" = as left). The
    // controller is waited for up to 6 s; it may also show up a little later than the window.
    property bool startModeDone: false
    // tentative: at the start without a controller (yet) the mode without one right away, not
    // only after the 6 s (else PREPARATION / PLAYER switched while the library was in use).
    // The mode without a controller was set already at the start (tentative): when still no
    // controller is there after 6 s, it is not set again (the user may have switched since).
    property bool startModeTentativeDone: false
    function applyStartMode(withMixer, tentative) {
        if (root.startModeDone)
            return;
        if (!tentative)
            root.startModeDone = true;
        if (!withMixer && !tentative && root.startModeTentativeDone)
            return;
        if (tentative)
            root.startModeTentativeDone = true;
        const mode = Mixxx.Config.androidSetting(withMixer ? "start_mode_mixer" : "start_mode_nomixer", withMixer ? "dj" : "last");
        if (mode === "dj") {
            AdvSettings.playerMode = false;
        } else if (mode === "player") {
            AdvSettings.playerMode = true;
            AdvSettings.prepMode = false;
        } else if (mode === "prep") {
            AdvSettings.playerMode = true;
            AdvSettings.prepMode = true;
        }
    }
    Connections {
        function onChanged() {
            if (!root.startModeDone && Mixxx.DeviceStatus.controllerConnected)
                root.applyStartMode(true);
        }

        target: Mixxx.DeviceStatus
    }
    Timer {
        interval: 6000
        running: !root.startModeDone

        onTriggered: root.applyStartMode(Mixxx.DeviceStatus.controllerConnected)
    }
    readonly property bool startupControllerOk: Mixxx.DeviceStatus.controllerConnected || root.startupElapsed >= 6000
    readonly property bool startupEffectOk: {
        const slot = Mixxx.EffectsManager.getEffectSlot(1, 1);
        return slot && slot.loaded;
    }
    Timer {
        interval: 250
        repeat: true
        running: !root.appReady

        onTriggered: {
            root.startupElapsed += 250;
            // PLAYER mode needs neither the controller nor the effects.
            if (root.playerMode && root.startupElapsed >= 1200)
                root.appReady = true;
            else if (root.startupElapsed >= 2000 && root.startupControllerOk &&
                    (root.startupEffectOk || root.startupElapsed >= 8000))
                root.appReady = true;
        }
    }
    Rectangle {
        anchors.fill: parent
        // PLAYER mode: the colours of the music player.
        color: root.playerMode ? "#101014" : "#0b0f14"
        opacity: root.appReady ? 0.0 : 1.0
        visible: opacity > 0
        z: 10000

        Behavior on opacity {
            NumberAnimation { duration: 350 }
        }

        Column {
            anchors.centerIn: parent
            spacing: 18

            Row {
                anchors.horizontalCenter: parent.horizontalCenter

                Text {
                    color: "#ffffff"
                    font.bold: true
                    font.letterSpacing: 4
                    font.pixelSize: root.splashLogoSize
                    text: "FL"
                }
                Text {
                    color: root.playerMode ? "#ff7a2f" : "#27a8e0"
                    font.bold: true
                    font.letterSpacing: 4
                    font.pixelSize: root.splashLogoSize
                    text: "XXX"
                }
                Text {
                    color: "#ffffff"
                    font.bold: true
                    font.letterSpacing: 4
                    font.pixelSize: root.splashLogoSize
                    text: "3"
                }
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: "#8a8a8a"
                font.pixelSize: Math.round(Math.min(root.height * 0.035, root.width * 0.045))
                text: root.playerMode ? "Musik wird geladen …" : (root.startupControllerOk ? (root.startupEffectOk ? "Starting ..." : "Loading effects ...")
                                               : "Looking for the controller ...")
            }
        }
        // Touches do not get through while the start screen is visible.
        MouseArea {
            anchors.fill: parent
        }
    }
    // The Android BACK key does not close the app at once: it asks first (the
    // same question as the X at the top right).
    focus: true
    Keys.onBackPressed: event => {
        event.accepted = true;
        root.backPressed();
    }
    // Also from main.qml, when no item had the focus.
    function backPressed() {
        // PLAYER mode: one step back in the player (its own question before closing).
        if (root.playerMode && playerLoader.item)
            playerLoader.item.backPressed();
        else
            quitDialog.open();
    }
    // NIGHT: the system brightness (never brighter than NORMAL, even when the system is
    // already at its dimmest in the dark) with a dark layer and a warm orange tint over everything
    // (touches pass through).
    Rectangle {
        anchors.fill: parent
        z: 9999
        color: "#000000"
        opacity: Math.round(brightnessProxy.value) === 0 ? 0.45 : 0
        visible: opacity > 0
    }
    Rectangle {
        anchors.fill: parent
        z: 10000
        color: "#ff6a00"
        opacity: Math.round(brightnessProxy.value) === 0 ? 0.10 : 0
        visible: opacity > 0
    }
    // Long press on a library button (CDJ view): on which side should it open?
    Popup {
        // ESC closes it (keyboard focus while open).
        focus: true
        id: sidePicker

        property string buttonName: ""

        anchors.centerIn: parent
        modal: true
        padding: 16
        z: 20000

        background: Rectangle {
            border.color: "#5a5a5a"
            color: "#141414"
        }

        Column {
            spacing: 12

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: "#e0e0e0"
                font.bold: true
                font.pixelSize: Math.round(root.height * 0.04)
                text: sidePicker.buttonName + " ON"
            }
            Row {
                spacing: 14

                Repeater {
                    model: [1, 2]

                    Rectangle {
                        required property int modelData

                        border.color: "#cfcfcf"
                        color: pickTap.pressed ? "#3a3a3a" : "#202020"
                        height: Math.round(root.height * 0.1)
                        width: Math.round(root.height * 0.3)

                        Text {
                            anchors.centerIn: parent
                            color: "#e0e0e0"
                            font.bold: true
                            font.pixelSize: Math.round(root.height * 0.04)
                            text: "DECK " + parent.modelData
                        }
                        TapHandler {
                            id: pickTap

                            onTapped: {
                                sidePicker.close();
                                root.topButton(sidePicker.buttonName, parent.modelData);
                            }
                        }
                    }
                }
            }
        }
    }
    // INFO of the track of a deck (the "i" in the header of the CDJ view).
    Popup {
        // ESC closes it (keyboard focus while open).
        focus: true
        id: infoPopup

        readonly property var panel: root.deckPanelAt(Math.max(0, root.infoDeck - 1))
        readonly property var info: panel && panel.track ? panel.track : null

        anchors.centerIn: parent
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        modal: true
        padding: 20
        visible: root.infoDeck > 0
        z: 20000

        onClosed: root.infoDeck = 0

        background: Rectangle {
            border.color: "#5a5a5a"
            color: "#141414"
        }

        Column {
            spacing: 6
            width: Math.round(root.width * 0.6)

            Text {
                color: "#ffffff"
                elide: Text.ElideRight
                font.bold: true
                font.pixelSize: Math.round(root.height * 0.045)
                text: infoPopup.info ? infoPopup.info.title : ""
                width: parent.width
            }
            Repeater {
                model: infoPopup.info ? [
                    { label: "ARTIST", value: infoPopup.info.artist },
                    { label: "ALBUM", value: infoPopup.info.album },
                    { label: "GENRE", value: infoPopup.info.genre },
                    { label: "YEAR", value: infoPopup.info.year },
                    { label: "KEY", value: infoPopup.panel.formatKey(infoPopup.info.keyText) },
                    { label: "LENGTH", value: infoPopup.panel.formatTime(infoPopup.info.duration) },
                    { label: "COMMENT", value: infoPopup.info.comment }
                ] : []

                Row {
                    required property var modelData

                    spacing: 12
                    visible: modelData.value !== undefined && String(modelData.value) !== ""

                    Text {
                        color: "#8a8a8a"
                        font.pixelSize: Math.round(root.height * 0.03)
                        text: parent.modelData.label
                        width: Math.round(root.width * 0.13)
                    }
                    Text {
                        color: "#e0e0e0"
                        elide: Text.ElideRight
                        font.pixelSize: Math.round(root.height * 0.032)
                        text: String(parent.modelData.value)
                        width: Math.round(root.width * 0.45)
                    }
                }
            }
        }
    }
    Popup {
        // ESC closes it (keyboard focus while open).
        focus: true
        id: quitDialog

        anchors.centerIn: parent
        closePolicy: Popup.CloseOnEscape
        modal: true
        padding: 20
        z: 20000

        background: Rectangle {
            border.color: "#5a5a5a"
            color: "#141414"
        }

        Column {
            spacing: 16

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: "#e0e0e0"
                font.bold: true
                font.pixelSize: Math.round(root.height * 0.05)
                text: "CLOSE FLXXX3?"
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: "#9a9a9a"
                font.pixelSize: Math.round(root.height * 0.035)
                text: "Playback stops."
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 16

                Repeater {
                    model: ["CANCEL", "CLOSE"]

                    Rectangle {
                        required property string modelData

                        border.color: modelData === "CLOSE" ? "#ff6a6a" : "#5a5a5a"
                        color: btnTap.pressed ? "#3a3a3a" : "#202020"
                        height: Math.round(root.height * 0.1)
                        width: Math.round(root.height * 0.3)

                        Text {
                            anchors.centerIn: parent
                            color: parent.modelData === "CLOSE" ? "#ff6a6a" : "#e0e0e0"
                            font.bold: true
                            font.pixelSize: Math.round(root.height * 0.04)
                            text: parent.modelData
                        }
                        TapHandler {
                            id: btnTap

                            onTapped: {
                                quitDialog.close();
                                if (parent.modelData === "CLOSE")
                                    Mixxx.DeviceStatus.quitApp();
                            }
                        }
                    }
                }
            }
        }
    }
}
