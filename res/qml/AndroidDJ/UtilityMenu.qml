import "../AdvSettings"
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Window 2.12
import "." as DJ

// Utility ("SHORTCUT") screen modelled on the XDJ-RX3. For now it only shows
// the controls; the functions are added step by step.
Rectangle {
    id: root

    // Size unit: both columns (31.4 u) next to each other; the right one with the mode buttons
    // above it needs about 33 units of height (with BEAT MATCH 37), for low screens (phones).
    readonly property real u: Math.max(7, Math.floor(Math.min(width / 66, height / (cdjView ? 37 : 33))))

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

    // ---- layout: two columns of the same width, each a grid of three cells, so that all
    // edges stand below each other ----
    readonly property real gap: root.u * 0.8
    readonly property real colW: root.u * 31.4
    readonly property real cell: (root.colW - 2 * root.gap) / 3
    readonly property real rowH: root.u * 2.6
    // A caption with its control below; `span`: how many cells wide.
    component Field: Column {
        property int span: 1
        property alias text: caption.text

        spacing: 3
        width: root.cell * span + root.gap * (span - 1)

        DJ.FieldLabel { id: caption; elide: Text.ElideRight; font.pixelSize: root.u * 0.85; width: parent.width }
    }
    // A single button.
    component Key: Rectangle {
        id: key

        property alias text: keyText.text
        readonly property alias pressed: keyTap.pressed

        signal tapped

        border.color: "#cfcfcf"
        color: keyTap.pressed ? "#3a3a3a" : "#2a2a2a"
        height: root.rowH

        Text {
            id: keyText

            anchors.centerIn: parent
            color: "#ffffff"
            font.bold: true
            font.pixelSize: root.u * 0.9
        }
        TapHandler {
            id: keyTap

            onTapped: key.tapped()
        }
    }

    // The mode, with the same symbols as in the Utility of the player.
    Row {
        spacing: root.gap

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
                height: root.u * 3
                width: root.cell

                Row {
                    anchors.centerIn: parent
                    spacing: root.u * 0.4

                    DJ.PlayerIcon {
                        anchors.verticalCenter: parent.verticalCenter
                        color: modeTile.active ? "#27a8e0" : "#ffffff"
                        height: Math.round(root.u * 1.3)
                        name: modeTile.modelData.icon
                        width: height
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#ffffff"
                        font.bold: true
                        font.pixelSize: root.u * 0.85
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
    // SEND LOG (test version: the logs in one file, by mail, WhatsApp ...) and ADVANCED SETTINGS.
    Row {
        spacing: root.gap

        anchors {
            right: parent.right
            rightMargin: root.u
            top: parent.top
            topMargin: root.u * 0.5
        }

        Key {
            border.color: "#4a4a4a"
            height: root.u * 3
            text: "SEND LOG"
            visible: AdvSettings.sendLogButton
            width: root.cell

            onTapped: Mixxx.DeviceStatus.sendLog()
        }
        Key {
            border.color: "#4a4a4a"
            height: root.u * 3
            text: "ADVANCED SETTINGS"
            width: root.cell * 2 + root.gap

            onTapped: root.advancedRequested()
        }
    }
    // Left column: what the decks do and what their waveforms show.
    Column {
        spacing: root.u * 0.35
        width: root.colW

        anchors {
            left: parent.left
            leftMargin: root.u
            top: parent.top
            topMargin: root.u * 3.9
        }

        DJ.SectionTitle { u: root.u; text: "DECK"; width: parent.width }
        Row {
            spacing: root.gap

            Field {
                span: 1
                text: "TIME"

                DJ.Segmented {
                    currentIndex: root.showRemain ? 1 : 0
                    fontSize: root.u * 0.9
                    height: root.rowH
                    labels: ["TIME", "REMAIN"]
                    width: parent.width

                    onActivated: index => root.showRemainSelected(index === 1)
                }
            }
            Field {
                span: 1
                text: "AUTO CUE"

                DJ.Segmented {
                    currentIndex: root.autoCue ? 1 : 0
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["OFF", "ON"]
                    width: parent.width

                    onActivated: index => root.autoCueSelected(index === 1)
                }
            }
            Field {
                span: 1
                text: "LOAD LOCK"

                // ON: no track can be loaded into a deck that plays.
                DJ.Segmented {
                    currentIndex: Mixxx.Config.androidSetting("loadLock", "1") === "1" ? 1 : 0
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["OFF", "ON"]
                    width: parent.width

                    onActivated: index => Mixxx.Config.setAndroidSetting("loadLock", index === 1 ? "1" : "0")
                }
            }
        }
        Row {
            spacing: root.gap

            Field {
                span: 1
                text: "QUANTIZE"

                DJ.Segmented {
                    currentIndex: quantize1.value > 0 ? 1 : 0
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["OFF", "ON"]
                    width: parent.width

                    onActivated: index => {
                        quantize1.value = index;
                        quantize2.value = index;
                    }
                }
            }
            Field {
                span: 2
                text: "QUANTIZE BEAT VALUE"

                DJ.Segmented {
                    currentIndex: Math.max(0, ["1/8", "1/4", "1/2", "1"].indexOf(root.quantizeBeat))
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["1/8", "1/4", "1/2", "1"]
                    width: parent.width

                    onActivated: index => root.quantizeBeatSelected(labels[index])
                }
            }
        }
        DJ.SectionTitle { u: root.u; text: "WAVEFORM"; width: parent.width }
        Row {
            id: colorRow

            spacing: root.gap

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
                    width: root.cell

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
        // Warning before the end of the track: the waveform blinks red, the closer the end the
        // stronger.
        Row {
            spacing: root.gap

            Field {
                span: 3
                text: "TRACK END WARNING"

                DJ.Segmented {
                    readonly property var values: [0, 10, 20, 30, 60]

                    currentIndex: values.indexOf(Mixxx.Config.waveformEndOfTrackWarningTime)
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["OFF", "10 s", "20 s", "30 s", "60 s"]
                    width: parent.width

                    onActivated: index => Mixxx.Config.waveformEndOfTrackWarningTime = values[index]
                }
            }
        }
        DJ.SectionTitle { u: root.u; text: "KEY"; width: parent.width }
        Row {
            spacing: root.gap

            Field {
                span: 2
                text: "KEY DISPLAY"

                DJ.Segmented {
                    currentIndex: root.keyCamelot ? 1 : 0
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["CLASSIC", "CAMELOT"]
                    width: parent.width

                    onActivated: index => root.keyCamelotSelected(index === 1)
                }
            }
            Field {
                span: 1
                text: "MATCHING KEYS"

                // Keys in the track lists that fit the key of the master deck are green.
                DJ.Segmented {
                    currentIndex: root.matchKeys ? 1 : 0
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["OFF", "ON"]
                    width: parent.width

                    onActivated: index => root.matchKeysSelected(index === 1)
                }
            }
        }
    }
    // Right column: sound, then the screen.
    Column {
        spacing: root.u * 0.35
        width: root.colW

        anchors {
            right: parent.right
            rightMargin: root.u
            top: parent.top
            topMargin: root.u * 3.9
        }

        DJ.SectionTitle { u: root.u; text: "MIXER"; width: parent.width }
        Row {
            spacing: root.gap

            Field {
                span: 1
                text: "EQ / ISO"

                // ISO (default): the bands are killed at the end stop. EQ: at most -26 dB.
                DJ.Segmented {
                    currentIndex: eqMode.value > 0.5 ? 0 : 1
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["EQ", "ISO"]
                    width: parent.width

                    onActivated: index => {
                        eqMode.value = index === 0 ? 1 : 0;
                        Mixxx.Config.setAndroidSetting("eqMode", index === 0 ? "1" : "0");
                    }
                }
            }
            Field {
                span: 1
                text: "CROSSFADER"

                DJ.Segmented {
                    currentIndex: root.crossfaderOn ? 1 : 0
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["OFF", "ON"]
                    width: parent.width

                    onActivated: index => {
                        root.crossfaderOn = index === 1;
                        Mixxx.Config.setAndroidSetting("crossfader", index === 1 ? "1" : "0");
                    }
                }
            }
            Field {
                span: 1
                text: "AUTO GAIN"

                // Every track is measured once (loudness) and played at about the same loudness.
                // Only for the DJ mode, PLAYER and PREPARATION have their own switch.
                DJ.Segmented {
                    currentIndex: AdvSettings.values.autoGain === 0 ? 0 : 1
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["OFF", "ON"]
                    width: parent.width

                    onActivated: index => AdvSettings.set("autoGain", index)
                }
            }
        }
        Field {
            span: 3
            text: "CHANNEL FADER CURVE"

            Row {
                id: curveRow

                readonly property int current: Math.round(faderCurve.value)

                spacing: root.gap

                Repeater {
                    model: 3

                    Rectangle {
                        id: curveTile

                        required property int index

                        border.color: "#cfcfcf"
                        color: curveRow.current === index ? "#1fb0f0" : "#2a2a2a"
                        height: root.rowH
                        width: root.cell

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
        }
        DJ.SectionTitle { u: root.u; text: "OUTPUT"; width: parent.width }
        Row {
            spacing: root.gap

            Field {
                span: 2
                text: headSplit.value > 0 ? "HEADPHONES: 1 EAR CUE, 1 MASTER" : "HEADPHONES"

                // MONO SPLIT: the cue on one ear, the master on the other (see enginemixer.cpp).
                DJ.Segmented {
                    currentIndex: headSplit.value > 0 ? 0 : 1
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["MONO SPLIT", "STEREO"]
                    width: parent.width

                    onActivated: index => headSplit.value = index === 0 ? 1 : 0
                }
            }
            // PC: the settings of the outputs (MASTER, STREAM OUTPUT). Phone: MASTER directly.
            Field {
                span: 1
                text: "MASTER / STREAM"
                visible: root.desktop

                Key {
                    text: "SETTINGS  \u203A"
                    width: parent.width

                    onTapped: outputMenu.open()
                }
            }
            Field {
                span: 1
                text: "MASTER"
                visible: !root.desktop

                DJ.Segmented {
                    currentIndex: monoMixdown.value > 0 ? 0 : 1
                    fontSize: root.u * 0.8
                    height: root.rowH
                    labels: ["MONO", "STEREO"]
                    width: parent.width

                    onActivated: index => monoMixdown.value = index === 0 ? 1 : 0
                }
            }
        }
        // Recording of the set (the master output). SETTINGS: format and folder.
        Row {
            spacing: root.gap

            Field {
                span: 1
                text: "RECORDING: " + root.recordFormat

                Key {
                    text: "SETTINGS  \u203A"
                    width: parent.width

                    onTapped: recordingMenu.open()
                }
            }
            // REC: starts / stops; while recording it is red and shows the time.
            Field {
                span: 2
                text: " "

                Key {
                    border.color: root.recording ? "#ff4040" : "#cfcfcf"
                    color: root.recording ? "#c81e1e" : (pressed ? "#3a3a3a" : "#2a2a2a")
                    text: root.recording ? "STOP  " + (Mixxx.Recording.durationText || "00:00") : "\u25CF REC"
                    width: parent.width

                    onTapped: recordToggle.trigger()
                }
            }
        }
        DJ.SectionTitle { u: root.u; text: "DISPLAY"; width: parent.width }
        Row {
            spacing: root.gap

            Field {
                span: 1
                text: "SCREEN LAYOUT"

                DJ.Segmented {
                    currentIndex: root.cdjView ? 1 : 0
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["XDJ", "CDJ"]
                    width: parent.width

                    onActivated: index => root.cdjViewSelected(index === 1)
                }
            }
            Field {
                span: 1
                text: "DECKS"

                DJ.Segmented {
                    currentIndex: root.fourDecks ? 1 : 0
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["2", "4"]
                    width: parent.width

                    onActivated: index => root.fourDecksSelected(index === 1)
                }
            }
            // Computer: the DJ mode over the whole monitor or in a maximized window (F11 too).
            Field {
                span: 1
                text: "FULL SCREEN"
                visible: root.desktop

                DJ.Segmented {
                    currentIndex: root.Window.window && root.Window.window.djFullScreen ? 1 : 0
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["OFF", "ON"]
                    width: parent.width

                    onActivated: index => root.Window.window.setDjFullScreen(index === 1)
                }
            }
        }
        Row {
            visible: root.cdjView
            spacing: root.gap

            Field {
                span: 3
                text: "BEAT MATCH"

                DJ.Segmented {
                    currentIndex: root.beatMatchMode
                    fontSize: root.u * 0.95
                    height: root.rowH
                    labels: ["OFF", "WAVEFORM", "PHASE"]
                    width: parent.width

                    onActivated: index => root.beatMatchModeSelected(index)
                }
            }
        }
    }
    OutputMenu {
        id: outputMenu
    }
    RecordingMenu {
        id: recordingMenu

        format: root.recordFormat
        folder: root.recordDir
        recording: root.recording

        onFolderSelected: path => {
            root.recordDir = path;
            Mixxx.Config.setAndroidSetting("recordDir", path);
        }
        onFormatSelected: name => {
            root.recordFormat = name;
            Mixxx.Config.setAndroidSetting("recordFormat", name);
        }
    }
}
