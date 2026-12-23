import "../AdvSettings"
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import "." as DJ

// Utility ("SHORTCUT") screen modelled on the XDJ-RX3. For now it only shows
// the controls; the functions are added step by step.
Rectangle {
    id: root

    // Sized so that both columns (34 u and 28 u wide) fit next to each other.
    // Size unit: the left column with the mode buttons below it needs about 31 units of height
    // (with BEAT MATCH 35), so that it fits on low screens (phones) too.
    readonly property real u: Math.max(7, Math.floor(Math.min(width / 66, height / (cdjView ? 35 : 31))))

    // Shared with the main window (two-way through the signals below).
    property bool showRemain: true
    property bool keyCamelot: true
    property bool matchKeys: true
    property bool autoCue: false
    property bool cdjView: false
    // DECKS: 2 or 4 decks on the screen and in the mixer.
    property bool fourDecks: false
    property int beatMatchMode: 1
    property string quantizeBeat: "1"
    // Windows / desktop: some points are grouped differently (OUTPUT).
    readonly property bool desktop: Qt.platform.os !== "android"

    // Blocks touches for the main window below (BEAT FX etc.).
    MouseArea {
        acceptedButtons: Qt.AllButtons
        anchors.fill: parent
        preventStealing: true
        onWheel: wheel => wheel.accepted = true
    }

    signal advancedRequested
    // "dj", "player" or "prep"
    signal modeRequested(string mode)
    signal showRemainSelected(bool remain)
    signal keyCamelotSelected(bool camelot)
    signal matchKeysSelected(bool on)
    signal autoCueSelected(bool on)
    signal cdjViewSelected(bool on)
    signal fourDecksSelected(bool on)
    signal beatMatchModeSelected(int mode)
    signal quantizeBeatSelected(string beat)

    color: "#0a0a0a"

    Mixxx.ControlProxy { id: headSplit; group: "[Master]"; key: "headSplit" }
    Mixxx.ControlProxy { id: monoMixdown; group: "[Master]"; key: "mono_mixdown" }
    Mixxx.ControlProxy { id: eqMode; group: "[AndroidDJ]"; key: "eq_mode" }
    Mixxx.ControlProxy { id: faderCurve; group: "[AndroidDJ]"; key: "fader_curve" }
    Mixxx.ControlProxy { id: quantize1; group: "[Channel1]"; key: "quantize" }
    Mixxx.ControlProxy { id: quantize2; group: "[Channel2]"; key: "quantize" }
    Mixxx.ControlProxy { id: orientation1; group: "[Channel1]"; key: "orientation" }
    Mixxx.ControlProxy { id: orientation2; group: "[Channel2]"; key: "orientation" }
    // Crossfader: off by default (both channels in the middle position, the
    // crossfader does not act), on = channel 1 left, channel 2 right.
    property bool crossfaderOn: false
    onCrossfaderOnChanged: {
        orientation1.value = crossfaderOn ? 0 : 1;
        orientation2.value = crossfaderOn ? 2 : 1;
    }
    Component.onCompleted: {
        // TRACK END WARNING is OFF by default (Mixxx starts with 30 s): set it once, after that
        // the choice of the user stays.
        if (Mixxx.Config.androidSetting("endWarnInit", "") !== "1") {
            Mixxx.Config.waveformEndOfTrackWarningTime = 0;
            Mixxx.Config.setAndroidSetting("endWarnInit", "1");
        }
        const curve = parseInt(Mixxx.Config.androidSetting("faderCurve", "1"));
        faderCurve.value = isNaN(curve) ? 1 : curve;
        root.crossfaderOn = Mixxx.Config.androidSetting("crossfader", "0") === "1";
        // set once more: the value may not have changed from the default of the property
        orientation1.value = root.crossfaderOn ? 0 : 1;
        orientation2.value = root.crossfaderOn ? 2 : 1;
    }
    // Recording ([Recording] status: 0 off, 1 starting, 2 recording).
    Mixxx.ControlProxy { id: recordStatus; group: "[Recording]"; key: "status" }
    Mixxx.ControlProxy { id: recordToggle; group: "[Recording]"; key: "toggle_recording" }
    readonly property bool recording: recordStatus.value > 0
    property string recordFormat: Mixxx.Config.androidSetting("recordFormat", "WAV")
    // Folder of the recordings: empty = the default (Music/FLXXX3).
    property string recordDir: Mixxx.Config.androidSetting("recordDir", "")
    Mixxx.ControlProxy { id: brightnessProxy; group: "[AndroidDJ]"; key: "brightness" }

    // SEND LOG (test version): the logs in one file, by mail, WhatsApp ...
    Rectangle {
        border.color: sendLogTap.pressed ? "#1f8fe0" : "#4a4a4a"
        color: sendLogTap.pressed ? "#3a3a3a" : "#202020"
        height: root.u * 3.2
        visible: AdvSettings.sendLogButton
        width: root.u * 10

        anchors {
            right: advancedButton.left
            rightMargin: root.u * 0.4
            top: advancedButton.top
        }

        Text {
            anchors.centerIn: parent
            color: "#ffffff"
            font.bold: true
            font.pixelSize: root.u * 1.0
            text: "SEND LOG"
        }
        TapHandler {
            id: sendLogTap

            onTapped: Mixxx.DeviceStatus.sendLog()
        }
    }
    // Opens ADVANCED SETTINGS: top right, in the row of the mode tiles.
    Rectangle {
        id: advancedButton

        border.color: advancedTap.pressed ? "#1f8fe0" : "#4a4a4a"
        color: advancedTap.pressed ? "#3a3a3a" : "#202020"
        height: root.u * 3.2
        width: root.u * 17

        anchors {
            right: parent.right
            rightMargin: root.u
            top: parent.top
            topMargin: root.u * 0.5
        }

        Text {
            anchors.centerIn: parent
            color: "#ffffff"
            font.bold: true
            font.pixelSize: root.u * 1.0
            text: "ADVANCED SETTINGS"
        }
        TapHandler {
            id: advancedTap

            onTapped: root.advancedRequested()
        }
    }
    // The mode, with the same symbols as in the Utility of the player: top left, all tiles the
    // same size.
    Row {
        spacing: root.u * 0.4

        anchors {
            left: parent.left
            leftMargin: root.u
            top: parent.top
            topMargin: root.u * 0.5
        }

        Repeater {
            model: [
                { id: "dj", t: "DJ", icon: "disc" },
                { id: "player", t: "PLAYER", icon: "note" },
                { id: "prep", t: "PREPARATION", icon: "sliders" }]

            Rectangle {
                id: modeTile

                required property var modelData
                readonly property bool active: modelData.id === (!AdvSettings.playerMode ? "dj" : AdvSettings.prepMode ? "prep" : "player")

                border.color: active || modeTap.pressed ? "#27a8e0" : "#4a4a4a"
                border.width: active ? 2 : 1
                color: active ? "#13283a" : (modeTap.pressed ? "#3a3a3a" : "#202020")
                height: root.u * 3.2
                width: root.u * 11

                Row {
                    anchors.centerIn: parent
                    spacing: root.u * 0.5

                    DJ.PlayerIcon {
                        anchors.verticalCenter: parent.verticalCenter
                        color: modeTile.active ? "#27a8e0" : "#ffffff"
                        height: Math.round(root.u * 1.4)
                        name: modeTile.modelData.icon
                        width: height
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#ffffff"
                        font.bold: true
                        font.pixelSize: root.u * 0.9
                        text: modeTile.modelData.t
                    }
                }
                TapHandler {
                    id: modeTap

                    enabled: !modeTile.active
                    onTapped: root.modeRequested(modeTile.modelData.id)
                }
            }
        }
    }
    // Left column: deck settings and vinyl speed.
    Column {
        id: leftColumn

        spacing: root.u * 0.35
        width: root.u * 34

        anchors {
            left: parent.left
            leftMargin: root.u
            top: parent.top
            topMargin: root.u * 4.3
        }

        DJ.SectionTitle { u: root.u; text: "DECK SETTING"; width: parent.width }
        Row {
            spacing: root.u * 1.2

            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "TIME" }
                DJ.Segmented {
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    currentIndex: root.showRemain ? 1 : 0
                    labels: ["TIME", "REMAIN"]
                    width: root.u * 11

                    onActivated: index => root.showRemainSelected(index === 1)
                }
            }
            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "AUTO CUE" }
                DJ.Segmented {
                    currentIndex: root.autoCue ? 0 : 1
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    labels: ["ON", "OFF"]
                    width: root.u * 8

                    onActivated: index => root.autoCueSelected(index === 0)
                }
            }
            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "LOAD LOCK" }
                DJ.Segmented {
                    // LOCK: no track can be loaded into a deck that plays.
                    currentIndex: Mixxx.Config.androidSetting("loadLock", "1") === "1" ? 0 : 1
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    labels: ["LOCK", "UNLOCK"]
                    width: root.u * 11

                    onActivated: index => Mixxx.Config.setAndroidSetting("loadLock", index === 0 ? "1" : "0")
                }
            }
        }
        Row {
            spacing: root.u * 1.2

            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "QUANTIZE BEAT VALUE" }
                DJ.Segmented {
                    currentIndex: Math.max(0, ["1/8", "1/4", "1/2", "1"].indexOf(root.quantizeBeat))
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    labels: ["1/8", "1/4", "1/2", "1"]
                    width: root.u * 17

                    onActivated: index => root.quantizeBeatSelected(labels[index])
                }
            }
            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "QUANTIZE" }
                DJ.Segmented {
                    currentIndex: quantize1.value > 0 ? 0 : 1
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    labels: ["ON", "OFF"]
                    width: root.u * 8

                    onActivated: index => {
                        quantize1.value = index === 0 ? 1 : 0;
                        quantize2.value = index === 0 ? 1 : 0;
                    }
                }
            }
        }
        // Warning before the end of the track (the waveform blinks red behind the waves, the
        // closer the end the stronger).
        Column {
            spacing: 3

            DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "TRACK END WARNING (WAVEFORM BLINKS)" }
            DJ.Segmented {
                readonly property var values: [0, 10, 20, 30, 60]

                currentIndex: values.indexOf(Mixxx.Config.waveformEndOfTrackWarningTime)
                fontSize: root.u * 0.95
                height: root.u * 2.5
                labels: ["OFF", "10 s", "20 s", "30 s", "60 s"]
                width: root.u * 26

                onActivated: index => Mixxx.Config.waveformEndOfTrackWarningTime = values[index]
            }
        }
        DJ.SectionTitle { u: root.u; text: "DISPLAY"; width: parent.width }
        Row {
            spacing: root.u * 1.2

            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "KEY DISPLAY" }
                DJ.Segmented {
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    currentIndex: root.keyCamelot ? 1 : 0
                    labels: ["CLASSIC", "CAMELOT"]
                    width: root.u * 17

                    onActivated: index => root.keyCamelotSelected(index === 1)
                }
            }
            Column {
                spacing: 3

                // Keys in the track lists that fit the key of the master deck are green.
                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "MATCHING KEYS" }
                DJ.Segmented {
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    currentIndex: root.matchKeys ? 1 : 0
                    labels: ["OFF", "ON"]
                    width: root.u * 12

                    onActivated: index => root.matchKeysSelected(index === 1)
                }
            }
        }
        Row {
            spacing: root.u * 1.2

            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "SCREEN LAYOUT" }
                DJ.Segmented {
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    currentIndex: root.cdjView ? 1 : 0
                    labels: ["XDJ", "CDJ"]
                    width: root.u * 17

                    onActivated: index => root.cdjViewSelected(index === 1)
                }
            }
            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "DECKS" }
                DJ.Segmented {
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    currentIndex: root.fourDecks ? 1 : 0
                    labels: ["2", "4"]
                    width: root.u * 12

                    onActivated: index => root.fourDecksSelected(index === 1)
                }
            }
        }
        Column {
            spacing: 3
            visible: root.cdjView

            DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "BEAT MATCH" }
            DJ.Segmented {
                fontSize: root.u * 0.95
                height: root.u * 2.5
                currentIndex: root.beatMatchMode
                labels: ["OFF", "WAVEFORM", "PHASE"]
                width: root.u * 25

                onActivated: index => root.beatMatchModeSelected(index)
            }
        }
        Item { height: root.u * 0.4; width: 1 }
    }
    // Right column: waveform colour, mixer. (Library folders are added on the SOURCE screen.)
    Column {
        id: rightColumn

        spacing: root.u * 0.35
        width: root.u * 28

        anchors {
            right: parent.right
            rightMargin: root.u
            top: parent.top
            topMargin: root.u * 4.3
        }

        DJ.SectionTitle { u: root.u; text: "WAVEFORM COLOR"; width: parent.width }
        Row {
            id: colorRow

            // BLUE = simple one-colour signal, RGB = colour by frequency,
            // 3BAND = low/mid/high drawn in three colours.
            readonly property int current: Mixxx.Config.waveformType === Mixxx.WaveformDisplay.Type.Simple ? 0 : (Mixxx.Config.waveformType === Mixxx.WaveformDisplay.Type.Filtered ? 2 : 1)
            readonly property var types: [Mixxx.WaveformDisplay.Type.Simple, Mixxx.WaveformDisplay.Type.RGB, Mixxx.WaveformDisplay.Type.Filtered]

            Repeater {
                model: [
                    { name: "BLUE", colors: ["#0b3fd9", "#2a9dff", "#bfe6ff"] },
                    { name: "RGB", colors: ["#ff2d2d", "#2fe05a", "#2f7bff"] },
                    { name: "3BAND", colors: ["#2154d7", "#97632d", "#d5c2a2"] }
                ]

                Rectangle {
                    id: colorTile

                    required property int index
                    required property var modelData

                    border.color: "#cfcfcf"
                    color: colorRow.current === index ? "#1fb0f0" : "#2a2a2a"
                    height: root.u * 3.2
                    width: root.u * 8

                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: parent.top
                        anchors.topMargin: root.u * 0.4

                        Repeater {
                            model: colorTile.modelData.colors

                            Rectangle {
                                required property string modelData

                                color: modelData
                                height: root.u * 1.1
                                width: root.u * 1.4
                            }
                        }
                    }
                    Text {
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 2
                        anchors.horizontalCenter: parent.horizontalCenter
                        color: "#ffffff"
                        font.bold: true
                        font.pixelSize: root.u * 0.8
                        text: colorTile.modelData.name
                    }
                    TapHandler {
                        onTapped: Mixxx.Config.waveformType = colorRow.types[colorTile.index]
                    }
                }
            }
        }
        DJ.SectionTitle { u: root.u; text: "MIXER SETTING"; width: parent.width }
        Row {
            spacing: root.u * 1.2

            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "EQ / ISO" }
                // ISO (default): the bands are killed at the end stop. EQ: at most -26 dB.
                DJ.Segmented {
                    currentIndex: eqMode.value > 0.5 ? 0 : 1
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    labels: ["EQ", "ISO"]
                    width: root.u * 11

                    onActivated: index => {
                        eqMode.value = index === 0 ? 1 : 0;
                        Mixxx.Config.setAndroidSetting("eqMode", index === 0 ? "1" : "0");
                    }
                }
            }
            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "CROSSFADER" }
                DJ.Segmented {
                    currentIndex: root.crossfaderOn ? 0 : 1
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    labels: ["ON", "OFF"]
                    width: root.u * 11

                    onActivated: index => {
                        root.crossfaderOn = index === 0;
                        Mixxx.Config.setAndroidSetting("crossfader", index === 0 ? "1" : "0");
                    }
                }
            }
        }
        Row {
            spacing: root.u * 1.2

            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: headSplit.value > 0 ? "HEADPHONES: 1 EAR CUE, 1 MASTER" : "HEADPHONES" }
                DJ.Segmented {
                    // MONO SPLIT: the cue on one ear, the master on the other (see enginemixer.cpp).
                    currentIndex: headSplit.value > 0 ? 0 : 1
                    fontSize: root.u * 0.8
                    height: root.u * 2.5
                    labels: ["MONO SPLIT", "STEREO"]
                    width: root.u * 13

                    onActivated: index => headSplit.value = index === 0 ? 1 : 0
                }
            }
            Column {
                spacing: 3
                // Phone: MASTER directly here (there is no stream output).
                visible: !root.desktop

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "MASTER" }
                DJ.Segmented {
                    currentIndex: monoMixdown.value > 0 ? 0 : 1
                    fontSize: root.u * 0.8
                    height: root.u * 2.5
                    labels: ["MONO", "STEREO"]
                    width: root.u * 13

                    onActivated: index => monoMixdown.value = index === 0 ? 1 : 0
                }
            }
            // PC: OUTPUT opens the settings of the outputs (MASTER, STREAM OUTPUT, more later).
            Column {
                spacing: 3
                visible: root.desktop

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "OUTPUT" }
                Rectangle {
                    border.color: "#cfcfcf"
                    color: outputTap.pressed ? "#3a3a3a" : "#2a2a2a"
                    height: root.u * 2.5
                    width: root.u * 13

                    Text {
                        anchors.fill: parent
                        anchors.leftMargin: root.u * 0.4
                        anchors.rightMargin: root.u * 0.4
                        color: "#ffffff"
                        elide: Text.ElideRight
                        font.bold: true
                        font.pixelSize: root.u * 0.75
                        horizontalAlignment: Text.AlignHCenter
                        text: "SETTINGS  \u203A"
                        verticalAlignment: Text.AlignVCenter
                    }
                    TapHandler {
                        id: outputTap

                        onTapped: outputMenu.open()
                    }
                }
            }
        }
        Row {
            spacing: root.u * 1.2

            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "CHANNEL FADER CURVE" }
                Row {
                    id: curveRow

                    readonly property int current: Math.round(faderCurve.value)

                    Repeater {
                        model: 3

                        Rectangle {
                            id: curveTile

                            required property int index

                            border.color: "#cfcfcf"
                            color: curveRow.current === index ? "#1fb0f0" : "#2a2a2a"
                            height: root.u * 2.8
                            width: root.u * 5

                            DJ.FadeCurve {
                                anchors.fill: parent
                                kind: curveTile.index
                                selected: curveRow.current === curveTile.index
                            }
                            TapHandler {
                                onTapped: {
                                    faderCurve.value = curveTile.index;
                                    Mixxx.Config.setAndroidSetting("faderCurve", String(curveTile.index));
                                }
                            }
                        }
                    }
                }
                // AUTO GAIN: every track is measured once (loudness) and played at about the same
                // loudness. The value is kept with the advanced settings.
                // Phone: no gap, so that it stands next to the folder of the recordings.
                Item { height: root.u * 0.9; width: 1; visible: root.desktop }
                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "AUTO GAIN" }
                DJ.Segmented {
                    fontSize: root.u * 0.95
                    height: root.u * 2.5
                    currentIndex: AdvSettings.values.autoGain === 0 ? 0 : 1
                    labels: ["OFF", "ON"]
                    width: root.u * 12

                    onActivated: index => AdvSettings.set("autoGain", index === 1 ? 1 : 0)
                }
            }
            // Recording of the set (the master output): WAV or MP3, in Music/FLXXX3.
            Column {
                spacing: 3

                DJ.FieldLabel { font.pixelSize: root.u * 0.85; text: "RECORDING" }
                Row {
                    spacing: root.u * 0.4

                    DJ.Segmented {
                        // The format can only change while nothing is recorded.
                        enabled: !root.recording
                        currentIndex: root.recordFormat === "MP3" ? 1 : 0
                        fontSize: root.u * 0.8
                        height: root.u * 2.8
                        labels: ["WAV", "MP3"]
                        opacity: root.recording ? 0.5 : 1
                        width: root.u * 6.6

                        onActivated: index => {
                            root.recordFormat = index === 1 ? "MP3" : "WAV";
                            Mixxx.Config.setAndroidSetting("recordFormat", root.recordFormat);
                        }
                    }
                    // REC: starts / stops; while recording it is red and shows the time.
                    Rectangle {
                        border.color: root.recording ? "#ff4040" : "#cfcfcf"
                        color: root.recording ? "#c81e1e" : (recTap.pressed ? "#3a3a3a" : "#2a2a2a")
                        height: root.u * 2.8
                        width: root.u * 4.8

                        Text {
                            anchors.centerIn: parent
                            color: "#ffffff"
                            font.bold: true
                            font.pixelSize: root.u * 0.85
                            text: root.recording ? (Mixxx.Recording.durationText || "00:00") : "\u25CF REC"
                        }
                        TapHandler {
                            id: recTap

                            onTapped: recordToggle.trigger()
                        }
                    }
                }
                Text {
                    color: "#cfcfcf"
                    elide: Text.ElideMiddle
                    font.pixelSize: root.u * 0.75
                    text: root.recordDir !== "" ? root.recordDir : "Music/FLXXX3 (DEFAULT)"
                    width: root.u * 12
                }
                Row {
                    spacing: root.u * 0.4

                    Rectangle {
                        border.color: "#cfcfcf"
                        color: folderTap.pressed ? "#3a3a3a" : "#2a2a2a"
                        height: root.u * 2.8
                        opacity: root.recording ? 0.5 : 1
                        width: root.u * 5.6

                        Text {
                            anchors.centerIn: parent
                            color: "#ffffff"
                            font.bold: true
                            font.pixelSize: root.u * 0.8
                            text: "FOLDER"
                        }
                        TapHandler {
                            id: folderTap

                            // The folder can only change while nothing is recorded.
                            enabled: !root.recording
                            onTapped: recordFolderPicker.openAt(root.recordDir)
                        }
                    }
                    Rectangle {
                        border.color: "#8a8a8a"
                        color: defaultTap.pressed ? "#3a3a3a" : "#202020"
                        height: root.u * 2.8
                        visible: root.recordDir !== ""
                        width: root.u * 5.6

                        Text {
                            anchors.centerIn: parent
                            color: "#ffffff"
                            font.pixelSize: root.u * 0.8
                            text: "DEFAULT"
                        }
                        TapHandler {
                            id: defaultTap

                            enabled: !root.recording
                            onTapped: {
                                root.recordDir = "";
                                Mixxx.Config.setAndroidSetting("recordDir", "");
                            }
                        }
                    }
                }
            }
        }
    }
    OutputMenu {
        id: outputMenu
    }
    FolderPicker {
        id: recordFolderPicker

        title: "Folder for the recordings"

        onChosen: path => {
            root.recordDir = path;
            Mixxx.Config.setAndroidSetting("recordDir", path);
        }
    }
}
