import "../" as Skin
import "../AdvSettings"
import "../Theme"
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Shapes 1.12
import "." as DJ

// One deck panel modelled on the XDJ-RX3: deck number, title, time, tempo,
// BPM box and the overview waveform.
Rectangle {
    id: root

    required property string group
    required property int deckNumber
    property color accent: "#27a8e0"
    // Shared between both decks (set by MainWindow): remaining or elapsed time.
    property bool showRemain: true
    // Camelot (8A) instead of classic (Am) key names.
    property bool keyCamelot: true
    // MASTER (tempo reference): decided by MainWindow, shown in orange.
    property bool isMaster: false
    // 4 decks: the deck that a side of the controller controls now (framed in its colour).
    property bool controllerActive: false
    signal masterRequested()
    // Quantize beat value from the UTILITY menu (display; "1/8" .. "1").
    property string quantizeBeat: "1"
    // CDJ view: the BEAT LOOP / KEY SHIFT / BEAT JUMP buttons of the header and the INFO symbol
    // (the panels themselves are shown by the main window); openPopup = the one that is open.
    property string openPopup: ""
    signal popupRequested(string kind)
    signal infoRequested()

    readonly property var _camelotMinor: ({"Abm": 1, "G#m": 1, "Ebm": 2, "D#m": 2, "Bbm": 3, "A#m": 3, "Fm": 4, "Cm": 5, "Gm": 6, "Dm": 7, "Am": 8, "Em": 9, "Bm": 10, "F#m": 11, "Gbm": 11, "C#m": 12, "Dbm": 12})
    readonly property var _camelotMajor: ({"B": 1, "Cb": 1, "F#": 2, "Gb": 2, "Db": 3, "C#": 3, "Ab": 4, "G#": 4, "Eb": 5, "D#": 5, "Bb": 6, "A#": 6, "F": 7, "C": 8, "G": 9, "D": 10, "A": 11, "E": 12})
    readonly property var _classicMinor: ["", "Abm", "Ebm", "Bbm", "Fm", "Cm", "Gm", "Dm", "Am", "Em", "Bm", "F#m", "C#m"]
    readonly property var _classicMajor: ["", "B", "F#", "Db", "Ab", "Eb", "Bb", "F", "C", "G", "D", "A", "E"]

    // Converts the key text of the track to the selected notation. Unknown
    // texts are shown unchanged.
    function formatKey(rawText) {
        if (!rawText)
            return "";
        // Mixxx writes sharps and flats as special characters (F\u266fm). Tags with two
        // names ("D#m/Ebm"): the first one counts.
        const text = String(rawText).split("/")[0].trim().replace(/\u266f/g, "#").replace(/\u266d/g, "b");
        const pretty = name => name.replace(/#/g, "\u266f").replace(/([A-G])b/g, "$1\u266d");
        const m = /^(\d{1,2})([ABab])$/.exec(text);
        if (m) {
            const n = parseInt(m[1]);
            if (root.keyCamelot || n < 1 || n > 12)
                return text;
            return pretty(m[2].toUpperCase() === "A" ? root._classicMinor[n] : root._classicMajor[n]);
        }
        if (!root.keyCamelot)
            return pretty(text);
        const minor = root._camelotMinor[text];
        if (minor !== undefined)
            return minor + "A";
        const major = root._camelotMajor[text];
        if (major !== undefined)
            return major + "B";
        return rawText;
    }

    // Key of the track as a Camelot number (1..12) and letter ("A" minor, "B" major); 0 = unknown.
    function camelotOf(rawText) {
        if (!rawText)
            return { n: 0, letter: "A" };
        const text = String(rawText).split("/")[0].trim().replace(/\u266f/g, "#").replace(/\u266d/g, "b");
        const m = /^(\d{1,2})([ABab])$/.exec(text);
        if (m)
            return { n: parseInt(m[1]), letter: m[2].toUpperCase() };
        if (root._camelotMinor[text] !== undefined)
            return { n: root._camelotMinor[text], letter: "A" };
        if (root._camelotMajor[text] !== undefined)
            return { n: root._camelotMajor[text], letter: "B" };
        return { n: 0, letter: "A" };
    }
    // The key of the track moved by `semitones` (KEY SHIFT), written in the selected notation.
    // A semitone up is 7 steps clockwise on the Camelot wheel.
    function shiftedKey(rawText, semitones) {
        const c = root.camelotOf(rawText);
        if (c.n < 1 || c.n > 12)
            return rawText || "";
        // Whole semitones only: RESET (reset_key) can leave a fraction like 5.9999999.
        const steps = (((Math.round(semitones) * 7) % 12) + 12) % 12;
        const n = ((c.n - 1 + steps) % 12) + 1;
        if (root.keyCamelot)
            return n + c.letter;
        const name = c.letter === "A" ? root._classicMinor[n] : root._classicMajor[n];
        return name.replace(/#/g, "\u266f").replace(/([A-G])b/g, "$1\u266d");
    }
    // Where the track comes from: USB1 / USB2 (the sticks), else the device's own storage
    // (TAB on the tablet, PC on Windows).
    readonly property string sourceName: {
        if (!root.loaded || !root.track)
            return "";
        const location = decodeURIComponent(String(root.track.trackLocationUrl)).replace("file://", "");
        for (let slot = 1; slot <= Mixxx.DeviceStatus.slotIds.length; ++slot) {
            const info = Mixxx.DeviceStatus.stickInfo(slot);
            if (info.present && info.id) {
                // Android: the file path contains /<uuid>/ (/storage or /mnt/media_rw);
                // Windows: it starts with the drive (E:/).
                const path = String(info.path);
                const match = path.startsWith("/")
                        ? location.indexOf("/" + info.id + "/") >= 0
                        : location.toLowerCase().indexOf(path.toLowerCase()) >= 0;
                if (match)
                    return "USB" + slot;
            }
        }
        const own = Mixxx.DeviceStatus.tabletInfo().name;
        return own === "TABLET" ? "TAB" : own;
    }

    // Tap on the BPM shows buttons that correct a wrongly detected tempo
    // (half / double / 3:2 relations), closes itself after a few seconds.
    property bool bpmFixOpen: false

    // Tempo range steps like the Pioneer players: +-6 %, 10 %, 16 %, WIDE.
    readonly property var tempoRanges: [0.06, 0.10, 0.16, 1.0]
    readonly property string tempoRangeText: rateRangeControl.value >= 0.99
                                             ? "WIDE" : "\u00b1" + Math.round(rateRangeControl.value * 100) + "%"

    function cycleTempoRange() {
        let next = 0;
        for (let i = 0; i < tempoRanges.length; ++i) {
            if (Math.abs(tempoRanges[i] - rateRangeControl.value) < 0.005) {
                next = (i + 1) % tempoRanges.length;
                break;
            }
        }
        rateRangeControl.value = tempoRanges[next];
    }

    signal timeModeToggled

    Component.onCompleted: {
        // Fixed start range from ADVANCED SETTINGS > START (0 = the one used last).
        if (AdvSettings.values.startTempoRange > 0) {
            rateRangeControl.value = AdvSettings.values.startTempoRange;
            return;
        }
        // Start with one of the four steps (the saved range may be anything).
        for (let i = 0; i < tempoRanges.length; ++i) {
            if (Math.abs(tempoRanges[i] - rateRangeControl.value) < 0.005) {
                return;
            }
        }
        rateRangeControl.value = tempoRanges[0];
    }

    readonly property var player: Mixxx.PlayerManager.getPlayer(group)
    readonly property var track: player ? player.currentTrack : null
    readonly property bool loaded: player ? player.isLoaded : false
    // Position of the loaded track in the list it was loaded from (shown as TRACK).
    property string listPos: ""
    onTrackChanged: listPos = Mixxx.Config.androidSetting("listPos" + group, "")
    readonly property real elapsed: durationControl.value * playPositionControl.value
    readonly property real remaining: durationControl.value - elapsed
    readonly property real tempoPercent: (rateRatioControl.value - 1) * 100
    // Height the text sizes and the overview are based on. CDJ view: the panel is taller
    // (the main waveform lies in a gap below the title row), but its parts keep the size.
    property real layoutHeight: height
    // CDJ view: height of the gap between the title row and the metrics row, and the height of the
    // block below it (metrics row and overview).
    property real cdjGap: 0
    property real cdjLowerHeight: 0
    readonly property bool cdj: cdjGap > 0
    // CDJ view: one step of the type sizes, from the width of a deck (about 10.8 px).
    readonly property real cdjF: width / 62
    readonly property real unit: Math.max(8, root.layoutHeight / 14)

    // "mm:ss" and ".mmm" are shown in different sizes, like on the RX3.
    function formatTime(seconds) {
        if (!Number.isFinite(seconds) || seconds < 0) {
            seconds = 0;
        }
        const total = Math.floor(seconds);
        const m = Math.floor(total / 60);
        const s = total % 60;
        return (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s;
    }
    function formatMillis(seconds) {
        if (!Number.isFinite(seconds) || seconds < 0) {
            seconds = 0;
        }
        const ms = Math.floor((seconds - Math.floor(seconds)) * 1000);
        return "." + (ms < 10 ? "00" : (ms < 100 ? "0" : "")) + ms;
    }

    // CDJ view: everything behind the waveform and the deck data is black, no boxes.
    border.color: "#2a2a2a"
    border.width: root.cdj ? 0 : 1
    color: root.cdj ? "#000000" : "#0c0c0c"

    Mixxx.ControlProxy { id: bpmControl; group: root.group; key: "bpm" }
    Mixxx.ControlProxy { id: rateRatioControl; group: root.group; key: "rate_ratio" }
    Mixxx.ControlProxy { id: playPositionControl; group: root.group; key: "playposition" }
    Mixxx.ControlProxy { id: durationControl; group: root.group; key: "duration" }
    Mixxx.ControlProxy { id: rateRangeControl; group: root.group; key: "rateRange" }
    Mixxx.ControlProxy { id: fixHalve; group: root.group; key: "beats_set_halve" }
    Mixxx.ControlProxy { id: fixTwoThirds; group: root.group; key: "beats_set_twothirds" }
    Mixxx.ControlProxy { id: fixThreeHalves; group: root.group; key: "beats_set_threehalves" }
    Mixxx.ControlProxy { id: fixDouble; group: root.group; key: "beats_set_double" }
    Mixxx.ControlProxy { id: fixUndo; group: root.group; key: "beats_undo_adjustment" }
    Timer {
        id: bpmFixTimer

        interval: 8000
        onTriggered: root.bpmFixOpen = false
    }
    Mixxx.ControlProxy { id: autoCueControl; group: root.group; key: "auto_cue" }
    Mixxx.ControlProxy { id: playControl; group: root.group; key: "play" }
    Mixxx.ControlProxy { id: playIndicatorControl; group: root.group; key: "play_indicator" }
    Mixxx.ControlProxy { id: cueIndicatorControl; group: root.group; key: "cue_indicator" }
    Mixxx.ControlProxy { id: quantizeControl; group: root.group; key: "quantize" }
    Mixxx.ControlProxy { id: syncControl; group: root.group; key: "sync_enabled" }
    Mixxx.ControlProxy { id: keylockControl; group: root.group; key: "keylock" }
    Mixxx.ControlProxy { id: loopControl; group: root.group; key: "loop_enabled" }
    Mixxx.ControlProxy { id: fileBpmControl; group: root.group; key: "file_bpm" }
    Mixxx.ControlProxy { id: pitchAdjustControl; group: root.group; key: "pitch_adjust" }

    // Left column: deck number.
    Rectangle {
        id: deckColumn

        // Only a little lighter while the deck plays (and while the DECK field is held).
        color: deckHold.pressed ? "#505050" : (root.controllerActive ? root.accent
                : (playControl.value > 0 ? "#383838" : (root.cdj ? "#000000" : "#181818")))
        width: Math.round(root.unit * 3.2)

        // Hold the DECK field briefly: starts or stops the loaded track (like PLAY).
        TapHandler {
            id: deckHold

            enabled: root.loaded
            longPressThreshold: AdvSettings.values.longPressSec

            onLongPressed: playControl.value = playControl.value > 0 ? 0 : 1
        }

        anchors {
            bottom: parent.bottom
            left: parent.left
            top: parent.top
            // CDJ view (cdjGap > 0): only as high as the info box below the waveform,
            // like the PLAYER box of the CDJ-3000.
            topMargin: root.cdjGap > 0 ? titleRow.height + root.cdjGap : 0
        }

        Text {
            id: deckLabel

            color: root.controllerActive ? "#000000" : (playControl.value > 0 ? "#b8b8b8" : "#8a8a8a")
            font.pixelSize: Math.round(root.unit * 0.8)
            text: "DECK"

            anchors {
                horizontalCenter: parent.horizontalCenter
                top: parent.top
                topMargin: Math.round(root.unit * 0.4)
            }
        }
        Text {
            id: deckNumberText

            anchors {
                horizontalCenter: parent.horizontalCenter
                top: deckLabel.bottom
            }
            color: root.controllerActive ? "#000000" : "#ffffff"
            font.bold: true
            font.pixelSize: Math.round(root.unit * 2.4)
            text: root.deckNumber
        }
        // XDJ view: arrow that opens KEY SHIFT (over the waveform of the deck). Orange while
        // KEY SHIFT is open or the key is shifted.
        Rectangle {
            id: keyShiftButton

            readonly property bool active: root.openPopup === "KEY" || Math.abs(pitchAdjustControl.value) > 0.001

            border.color: root.openPopup === "KEY" ? "#ff9a2e" : "#4a4a4a"
            border.width: root.openPopup === "KEY" ? 2 : 1
            color: keyShiftTap.pressed ? "#3a3a3a" : "transparent"
            height: Math.round(root.unit * 2.25)
            visible: !root.cdj && root.loaded
            width: Math.round(root.unit * 2.2)

            anchors {
                horizontalCenter: parent.horizontalCenter
                top: deckNumberText.bottom
                topMargin: Math.round(root.unit * 0.2)
            }

            Shape {
                id: keyShiftArrow

                anchors.centerIn: parent
                height: Math.round(parent.height * 0.5)
                width: Math.round(height * 0.85)
                layer.enabled: true
                layer.samples: 4

                ShapePath {
                    fillColor: keyShiftButton.active ? "#ff9a2e" : "#d0d0d0"
                    startX: 0
                    startY: 0
                    strokeColor: "transparent"

                    PathLine { x: keyShiftArrow.width; y: keyShiftArrow.height / 2 }
                    PathLine { x: 0; y: keyShiftArrow.height }
                    PathLine { x: 0; y: 0 }
                }
            }
            TapHandler {
                id: keyShiftTap

                onTapped: root.popupRequested("KEY")
            }
        }
        // Track number and quantize setting at the bottom of the column (XDJ view; in the CDJ view
        // the track number lies in the row next to the switches).
        Column {
            spacing: 0
            visible: !root.cdj

            anchors {
                bottom: parent.bottom
                bottomMargin: Math.round(root.unit * 0.3)
                horizontalCenter: parent.horizontalCenter
            }

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: playControl.value > 0 ? "#b8b8b8" : "#8a8a8a"
                font.pixelSize: Math.round(root.unit * 0.6)
                text: "TRACK"
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: "#ffffff"
                font.bold: true
                font.pixelSize: Math.round(root.unit * 1.1)
                text: root.loaded && root.listPos !== "" ? root.listPos : "--"
            }
            Item { height: Math.round(root.unit * 0.3); width: 1 }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: playControl.value > 0 ? "#b8b8b8" : "#8a8a8a"
                font.pixelSize: Math.round(root.unit * 0.6)
                text: "QUANTIZE"
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: quantizeControl.value > 0 ? "#ffffff" : "#6a6a6a"
                font.bold: true
                font.pixelSize: Math.round(root.unit * 1.0)
                text: quantizeControl.value > 0 ? root.quantizeBeat : "OFF"
            }
        }
    }
    // Title row with key.
    Item {
        id: titleRow

        height: Math.round(root.unit * 3.2)
        // CDJ view: replaced by cdjHeader below (this item keeps its place for the anchors).
        visible: root.cdjGap <= 0

        anchors {
            left: parent.left
            leftMargin: (root.cdjGap > 0 ? 0 : deckColumn.width) + 6
            right: parent.right
            rightMargin: 4
            top: parent.top
        }

        Rectangle {
            id: keyBox

            // No frame around the key.
            border.width: 0
            color: "transparent"
            visible: root.loaded
            width: Math.round(titleRow.height * 1.5)

            anchors {
                bottom: parent.bottom
                bottomMargin: 3
                right: parent.right
                top: parent.top
                topMargin: 3
            }

            Text {
                anchors.centerIn: parent
                // White; orange while KEY SHIFT moves the key (shown with the shift, like the CDJ view).
                color: Math.abs(pitchAdjustControl.value) > 0.001 ? "#ff9a2e" : "#ffffff"
                font.bold: true
                font.pixelSize: Math.round(titleRow.height * 0.5)
                text: root.track ? root.shiftedKey(root.track.keyText, pitchAdjustControl.value) : ""
                // Diagnosis (2026-12-19: after a while no key above the BPM): what was shown.
                onTextChanged: () => {
                    if (text === "" && root.loaded)
                        console.warn("FLXXX3 deck key empty: track", !!root.track, "keyText",
                                root.track ? JSON.stringify(root.track.keyText) : "-",
                                "shift", pitchAdjustControl.value);
                }
            }
        }
        Text {
            id: titleText

            color: "#ffffff"
            elide: Text.ElideRight
            font.bold: true
            font.pixelSize: Math.round(root.unit * 1.15)
            text: root.loaded && root.track ? "\u266a " + root.track.title : ""

            anchors {
                left: parent.left
                right: keyBox.left
                rightMargin: 6
                top: parent.top
                topMargin: 1
            }
        }
        Text {
            color: "#9a9a9a"
            elide: Text.ElideRight
            font.pixelSize: Math.round(root.unit * 0.85)
            text: root.loaded && root.track ? root.track.artist : ""

            anchors {
                left: titleText.left
                right: titleText.right
                top: titleText.bottom
            }
        }
    }
    // CDJ view header (like the CDJ-3000): source, song name, length / BPM / key, INFO and the
    // three buttons that open BEAT LOOP, KEY SHIFT and BEAT JUMP.
    Item {
        id: cdjHeader

        height: titleRow.height
        visible: root.cdjGap > 0

        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
        }

        // Like the CDJ-3000: the row with the track data stands out in dark grey
        // (darker than before: #262626 was too bright).
        Rectangle {
            anchors.fill: parent
            color: "#141414"
        }
        Rectangle {
            id: sourceBox

            color: root.sourceName === "USB1" ? "#235f9c" : (root.sourceName === "USB2" ? "#1f7d62" : "#3a4a5e")
            height: parent.height
            visible: root.loaded
            width: parent.height

            Text {
                anchors.centerIn: parent
                color: "#ffffff"
                font.bold: true
                font.pixelSize: Math.round(root.unit * 0.95)
                text: root.sourceName
            }
        }
        Text {
            id: songName

            color: "#ffffff"
            elide: Text.ElideRight
            font.bold: true
            font.pixelSize: Math.round(root.unit * 1.2)
            text: root.loaded && root.track ? root.track.title : ""

            anchors {
                left: sourceBox.right
                leftMargin: Math.round(root.unit * 0.8)
                right: infoIcon.left
                rightMargin: 6
                top: parent.top
                topMargin: Math.round(root.unit * 0.3)
            }
        }
        Text {
            id: songDetails

            color: "#cfcfcf"
            elide: Text.ElideRight
            font.pixelSize: Math.round(root.unit * 1.0)
            text: {
                if (!root.loaded || !root.track)
                    return "";
                const bpm = fileBpmControl.value > 0 ? fileBpmControl.value.toFixed(1) : "--";
                return root.formatTime(durationControl.value) + "   " + bpm + "   "
                        + root.shiftedKey(root.track.keyText, pitchAdjustControl.value);
            }

            anchors {
                left: songName.left
                right: songName.right
                top: songName.bottom
            }
        }
        // INFO of the track.
        Rectangle {
            id: infoIcon

            border.color: "#cfcfcf"
            color: infoTap.pressed ? "#3a3a3a" : "transparent"
            height: width
            radius: width / 2
            visible: root.loaded
            width: Math.round(root.unit * 1.7)

            anchors {
                right: popupButtons.left
                rightMargin: Math.round(root.unit * 0.6)
                verticalCenter: parent.verticalCenter
            }

            Text {
                anchors.centerIn: parent
                color: "#ffffff"
                font.bold: true
                font.pixelSize: Math.round(parent.width * 0.65)
                text: "i"
            }
            TapHandler {
                id: infoTap

                onTapped: root.infoRequested()
            }
        }
        Row {
            id: popupButtons

            spacing: 4

            anchors {
                bottom: parent.bottom
                right: parent.right
                top: parent.top
            }

            Repeater {
                model: [
                    { kind: "LOOP", line1: "BEAT", line2: "LOOP" },
                    { kind: "KEY", line1: "KEY", line2: "SHIFT" },
                    { kind: "JUMP", line1: "BEAT", line2: "JUMP" }
                ]

                Rectangle {
                    id: popupButton

                    required property var modelData
                    // Orange while the function is in use (loop running, key shifted).
                    readonly property bool inUse: modelData.kind === "LOOP" ? loopControl.value > 0
                            : (modelData.kind === "KEY" ? Math.abs(pitchAdjustControl.value) > 0.001 : false)

                    border.color: root.openPopup === modelData.kind ? "#ff9a2e" : "transparent"
                    border.width: 2
                    color: popupTap.pressed ? "#555555" : (root.openPopup === modelData.kind ? "#4a4a4a" : "#3a3a3a")
                    height: parent.height
                    width: Math.round(root.unit * 4.6)

                    Column {
                        anchors.centerIn: parent

                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            color: popupButton.inUse ? "#ff9a2e" : "#e8e8e8"
                            font.pixelSize: Math.round(root.unit * 1.0)
                            text: popupButton.modelData.line1
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            color: popupButton.inUse ? "#ff9a2e" : "#e8e8e8"
                            font.pixelSize: Math.round(root.unit * 1.0)
                            text: popupButton.modelData.line2
                        }
                    }
                    TapHandler {
                        id: popupTap

                        enabled: root.loaded

                        onTapped: root.popupRequested(popupButton.modelData.kind)
                    }
                }
            }
        }
    }
    // Middle row: switches, time, tempo, BPM box.
    Item {
        id: metrics

        anchors {
            bottom: root.cdj ? overview.top : infoRow.top
            bottomMargin: root.cdj ? Math.round(root.cdjLowerHeight * 0.03) : 0
            left: deckColumn.right
            leftMargin: 6
            right: parent.right
            rightMargin: 4
            top: titleRow.bottom
            topMargin: root.cdjGap
        }

        // CDJ view: TRACK and the number of the track in the list.
        Item {
            id: trackBlock

            visible: root.cdj
            width: root.cdj ? Math.round(root.cdjF * 5.8) : 0

            anchors {
                bottom: parent.bottom
                left: parent.left
                top: parent.top
            }

            Text {
                id: trackLabel

                color: "#9a9a9a"
                font.pixelSize: Math.round(root.cdjLowerHeight * 0.06)
                text: "TRACK"

                anchors {
                    horizontalCenter: parent.horizontalCenter
                    top: parent.top
                    topMargin: Math.round(root.cdjLowerHeight * 0.06)
                }
            }
            Text {
                color: "#ffffff"
                font.bold: true
                font.pixelSize: Math.round(root.cdjLowerHeight * 0.22)
                text: root.loaded && root.listPos !== "" ? root.listPos : "--"

                anchors {
                    horizontalCenter: parent.horizontalCenter
                    top: trackLabel.bottom
                }
            }
        }
        Column {
            id: switchColumn

            spacing: 4

            anchors {
                left: root.cdj ? trackBlock.right : parent.left
                leftMargin: root.cdj ? Math.round(root.cdjF * 0.8) : 0
                verticalCenter: parent.verticalCenter
            }

            DJ.StatusChip {
                // Skip the silence at the start of a track when loading.
                active: autoCueControl.value > 0
                activeColor: root.cdj ? "#ffffff" : "#ff9a2e"
                fontSize: root.cdj ? root.cdjLowerHeight * 0.062 : root.unit * 0.8
                text: "AUTO CUE"
                width: quantizeChip.width

                onClicked: autoCueControl.value = autoCueControl.value > 0 ? 0 : 1
            }
            DJ.StatusChip {
                id: quantizeChip

                active: quantizeControl.value > 0
                activeColor: root.cdj ? "#ff9a2e" : "#ff6a3d"
                fontSize: root.cdj ? root.cdjLowerHeight * 0.062 : root.unit * 0.8
                text: "QUANTIZE"

                onClicked: quantizeControl.value = quantizeControl.value > 0 ? 0 : 1
            }
        }
        // Time: tap to switch between remaining and elapsed.
        Item {
            id: timeBlock

            width: Math.max(timeText.implicitWidth + millisText.implicitWidth + 4, timeLabel.width)

            anchors {
                bottom: parent.bottom
                left: switchColumn.right
                leftMargin: root.cdj ? Math.round(root.cdjF * 1.6) : 10
                top: parent.top
            }

            // "REMAIN / TIME": the selected mode is highlighted.
            Row {
                id: timeLabel

                spacing: 4

                Text {
                    color: root.showRemain ? "#ffffff" : "#5a5a5a"
                    font.bold: root.showRemain
                    font.pixelSize: root.cdj ? Math.round(root.cdjLowerHeight * 0.06) : Math.round(root.unit * 0.75)
                    text: "REMAIN"
                }
                Text {
                    color: root.showRemain ? "#5a5a5a" : "#ffffff"
                    font.bold: !root.showRemain
                    font.pixelSize: root.cdj ? Math.round(root.cdjLowerHeight * 0.06) : Math.round(root.unit * 0.75)
                    text: "/ TIME"
                }
            }
            Text {
                id: timeText

                color: "#ffffff"
                font.bold: true
                // XDJ view: about as large as in the CDJ view.
                font.pixelSize: Math.round(Math.min(root.cdj ? root.cdjLowerHeight * 0.29 : root.unit * 2.6,
                        (metrics.width - trackBlock.width - switchColumn.width - tempoBlock.width - bpmBox.width - 40) / 4.3))
                text: root.loaded ? root.formatTime(root.showRemain ? root.remaining : root.elapsed) : "00:00"

                anchors {
                    bottom: parent.bottom
                    left: parent.left
                }
            }
            Text {
                id: millisText

                color: "#ffffff"
                font.bold: true
                font.pixelSize: Math.round(timeText.font.pixelSize * 0.58)
                text: root.loaded ? root.formatMillis(root.showRemain ? root.remaining : root.elapsed) : ".000"

                anchors {
                    baseline: timeText.baseline
                    left: timeText.right
                }
            }
            MouseArea {
                anchors.fill: parent
                anchors.margins: -8

                onClicked: root.timeModeToggled()
            }
        }
        // BPM box (tap: tempo correction).
        Rectangle {
            id: bpmBox

            border.color: root.isMaster ? "#ff9a2e" : "#cfcfcf"
            border.width: 2
            color: "transparent"
            width: root.cdj ? Math.round(root.cdjF * 9.4) : Math.round(root.unit * 7.6)

            anchors {
                // With a track the info row below is collapsed and the middle row grows
                // by its height: the BPM box keeps the size it has without a track.
                bottom: parent.bottom
                bottomMargin: root.cdj ? 0 : (root.loaded && !root.bpmFixOpen ? Math.round(root.unit * 1.9) : 0)
                right: parent.right
                top: parent.top
                topMargin: root.cdj ? 2 : Math.round(root.unit * 0.3)
            }

            Text {
                color: root.isMaster ? "#ff9a2e" : "#8a8a8a"
                font.pixelSize: root.cdj ? Math.round(root.cdjLowerHeight * 0.06) : Math.round(root.unit * 0.7)
                text: "BPM"

                anchors {
                    left: parent.left
                    leftMargin: 4
                    top: parent.top
                }
            }
            // Top right: orange MASTER = tempo reference of the other deck, green
            // SYNC = follows the master.
            Text {
                color: root.isMaster ? "#ff9a2e" : "#27e07a"
                font.bold: true
                text: root.isMaster ? "MASTER" : "SYNC"
                font.pixelSize: root.cdj ? Math.round(root.cdjLowerHeight * 0.06) : Math.round(root.unit * 0.7)
                visible: root.isMaster || syncControl.value > 0

                anchors {
                    right: parent.right
                    rightMargin: 4
                    top: parent.top
                }
            }
            MouseArea {
                height: parent.height * 0.4
                width: parent.width * 0.55

                anchors {
                    right: parent.right
                    top: parent.top
                }

                onClicked: root.masterRequested()
            }
            Text {
                anchors {
                    bottom: parent.bottom
                    bottomMargin: 2
                    horizontalCenter: parent.horizontalCenter
                }
                color: root.isMaster ? "#ff9a2e" : "#ffffff"
                font.bold: true
                font.pixelSize: Math.round(Math.min(bpmBox.height * (root.cdj ? 0.62 : 0.46), root.cdj ? bpmBox.width / 3.05 : 1000))
                text: root.loaded && (bpmControl.value > 0 || rateRatioControl.value <= 0) ? bpmControl.value.toFixed(1) : ""
            }
            MouseArea {
                enabled: root.loaded

                anchors {
                    bottom: parent.bottom
                    left: parent.left
                    right: parent.right
                    top: parent.top
                    topMargin: parent.height * 0.4
                }

                // Tap on the BPM box chooses this deck as the MASTER.
                onClicked: root.masterRequested()
            }
        }
        // Tempo: range chip and percentage.
        Item {
            id: tempoBlock

            anchors {
                bottom: parent.bottom
                right: bpmBox.left
                rightMargin: 8
                top: parent.top
            }
            width: Math.round(root.cdjF * 11)

            Text {
                id: tempoLabel

                color: "#8a8a8a"
                font.pixelSize: root.cdj ? Math.round(root.cdjLowerHeight * 0.06) : Math.round(root.unit * 0.75)
                text: "TEMPO"
            }
            DJ.StatusChip {
                active: true
                activeColor: root.cdj ? "#ff7a2e" : "#ff6a3d"
                filled: root.cdj
                fontSize: root.cdj ? root.cdjLowerHeight * 0.06 : root.unit * 0.8
                text: root.tempoRangeText

                anchors {
                    left: tempoLabel.right
                    leftMargin: 6
                    verticalCenter: tempoLabel.verticalCenter
                }

                onClicked: root.cycleTempoRange()
            }
            Text {
                anchors {
                    bottom: parent.bottom
                    right: parent.right
                }
                color: Math.abs(root.tempoPercent) < 0.005 ? "#ffffff" : "#7fe0a0"
                font.pixelSize: Math.round(Math.min(root.cdj ? root.cdjLowerHeight * 0.22 : root.unit * 2.0,
                        tempoBlock.width / 3.1))
                text: (root.tempoPercent >= 0 ? "" : "-") + Math.abs(root.tempoPercent).toFixed(2) + "%"
            }
        }
    }
    // Indicators (or the tempo correction while open).
    Item {
        id: infoRow

        // Only used for "Not Loaded." and the tempo correction.
        height: root.loaded && !root.bpmFixOpen ? 0 : Math.round(root.unit * 1.9)

        anchors {
            bottom: root.cdj ? metrics.bottom : overview.top
            bottomMargin: root.cdj ? 0 : 2
            left: deckColumn.right
            leftMargin: 6
            right: parent.right
            rightMargin: 4
        }

        // CDJ view: the tempo correction lies over the metrics row.
        Rectangle {
            anchors.fill: parent
            color: "#000000"
            visible: root.cdj && root.bpmFixOpen
        }
        // Like the RX3 without a track: red "Not Loaded." instead of the indicators.
        Text {
            color: "#ff5a4d"
            font.pixelSize: Math.round(root.unit * 1.3)
            text: "Not Loaded."
            visible: !root.loaded && !root.cdj

            anchors {
                left: parent.left
                leftMargin: Math.round(root.unit * 6)
                verticalCenter: parent.verticalCenter
            }
        }
        Row {
            spacing: 4
            visible: root.bpmFixOpen

            anchors {
                left: parent.left
                verticalCenter: parent.verticalCenter
            }

            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: "#8a8a8a"
                font.pixelSize: root.unit * 0.8
                text: "BPM"
            }
            DJ.StatusChip {
                fontSize: root.unit * 0.85
                text: "\u00f72"

                onClicked: { fixHalve.trigger(); bpmFixTimer.restart(); }
            }
            DJ.StatusChip {
                fontSize: root.unit * 0.85
                text: "\u00d72/3"

                onClicked: { fixTwoThirds.trigger(); bpmFixTimer.restart(); }
            }
            DJ.StatusChip {
                fontSize: root.unit * 0.85
                text: "\u00d73/2"

                onClicked: { fixThreeHalves.trigger(); bpmFixTimer.restart(); }
            }
            DJ.StatusChip {
                fontSize: root.unit * 0.85
                text: "\u00d72"

                onClicked: { fixDouble.trigger(); bpmFixTimer.restart(); }
            }
            DJ.StatusChip {
                active: true
                activeColor: "#ff9a2e"
                fontSize: root.unit * 0.85
                text: "UNDO"

                onClicked: { fixUndo.trigger(); bpmFixTimer.restart(); }
            }
        }
    }
    // Overview of the whole track at the bottom of the panel.
    Skin.WaveformOverview {
        id: overview

        backgroundColor: root.cdj ? "#000000" : Theme.deckBackgroundColor
        group: root.group
        height: root.cdj ? Math.round(root.cdjLowerHeight * 0.38) : Math.round(root.layoutHeight * 0.28)

        anchors {
            bottom: parent.bottom
            bottomMargin: root.cdj ? Math.round(root.cdjLowerHeight * 0.13) : 0
            left: deckColumn.right
            // CDJ view: a little room between the DECK field and the overview (ADVANCED SETTINGS).
            leftMargin: root.cdjGap > 0 ? AdvSettings.values.overviewGap : 0
            // CDJ view: MT and KEY lie to the right of the overview.
            right: root.cdjGap > 0 ? mtColumn.left : parent.right
        }
    }
    // CDJ view: "Not Loaded." where the overview is.
    Text {
        color: "#ff5a4d"
        font.pixelSize: Math.round(root.cdjF * 1.8)
        text: "Not Loaded."
        visible: root.cdj && !root.loaded

        anchors {
            horizontalCenter: overview.horizontalCenter
            verticalCenter: overview.verticalCenter
        }
    }
    // CDJ view: MASTER TEMPO (key lock) and the key of the track (with the KEY SHIFT applied).
    Item {
        id: mtColumn

        height: overview.height
        visible: root.cdjGap > 0
        width: root.cdjGap > 0 ? Math.round(root.cdjF * 5.6) : 0

        anchors {
            bottom: parent.bottom
            bottomMargin: Math.round(root.cdjLowerHeight * 0.13)
            right: parent.right
        }

        Rectangle {
            id: mtButton

            border.color: keylockControl.value > 0 ? "#ff9a2e" : "#6a6a6a"
            border.width: 2
            color: mtTap.pressed ? "#2a2a2a" : "transparent"
            height: Math.round(root.cdjLowerHeight * 0.12)
            width: Math.round(root.cdjLowerHeight * 0.25)

            anchors {
                horizontalCenter: parent.horizontalCenter
                top: parent.top
            }

            Text {
                anchors.centerIn: parent
                color: keylockControl.value > 0 ? "#ff9a2e" : "#9a9a9a"
                font.bold: true
                font.pixelSize: Math.round(root.cdjLowerHeight * 0.09)
                text: "MT"
            }
            TapHandler {
                id: mtTap

                enabled: root.loaded

                onTapped: keylockControl.value = keylockControl.value > 0 ? 0 : 1
            }
        }
        // The key without a label, larger, in the middle of the space below MT.
        Item {
            anchors {
                bottom: parent.bottom
                left: parent.left
                right: parent.right
                top: mtButton.bottom
            }

            Text {
                id: tempoKeyText

                anchors.centerIn: parent
                color: Math.abs(pitchAdjustControl.value) > 0.001 ? "#ff9a2e" : "#ffffff"
                font.bold: true
                font.pixelSize: Math.round(Math.min(root.cdjLowerHeight * 0.15, parent.width / 2.6))
                text: root.loaded && root.track ? root.shiftedKey(root.track.keyText, pitchAdjustControl.value) : ""
                onTextChanged: () => {
                    if (tempoKeyText.text === "" && root.loaded)
                        console.warn("FLXXX3 deck key empty (tempo panel): track", !!root.track, "keyText",
                                root.track ? JSON.stringify(root.track.keyText) : "-",
                                "shift", pitchAdjustControl.value);
                }
            }
        }
    }

    // Frame of the deck a side of the controller controls now (4 decks).
    Rectangle {
        anchors.fill: parent
        border.color: root.accent
        border.width: 3
        color: "transparent"
        visible: root.controllerActive
        z: 100
    }
}
