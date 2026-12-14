import "../" as Skin
import "../AdvSettings"
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls
import QtQuick.Window
import "../Theme"
import "." as DJ

// The DJ view of the main window (decks, waveforms, mixer panels, UTILITY, ADVANCED SETTINGS).
// Its own file, loaded by MainWindow.qml only when the DJ mode is wanted: as a type in
// MainWindow.qml all its parts were compiled at every start, also in the PLAYER mode.
// The ids of MainWindow.qml (root, browser, ...) are seen here through the Loader.
Item {
    // PLAY / PAUSE (button or controller) closes the windows of the side buttons.
    function closeSideWindows() {
        colorFxButton.closeWindow();
        beatFxButton.closeWindow();
        jogwheelMenu.closeWindow();
        brightnessMenu.closeWindow();
    }
    function deckPanelAt(i) {
        return [deckPanel1, deckPanel2, deckPanel3, deckPanel4][i];
    }

    DJ.TopBar {
        opacity: root.djCovered ? 0 : 1
        id: topBar

        // PLAYER mode lies above: taps must not reach the DJ view (Qt hands taps to the
        // tap handlers below a covering area too).
        enabled: !root.playerMode

        height: root.topHeight

        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
        }

        activeButton: root.utilityOpen ? "UTILITY" : (root.browserOpen ? root.browserMode : "")

        onButtonClicked: name => root.topButton(name)
        onButtonLongPressed: name => {
            if (root.cdjView && name !== "UTILITY") {
                sidePicker.buttonName = name;
                sidePicker.open();
            }
        }
        onCloseRequested: quitDialog.open()
    }
    // Waveforms of both decks stacked on the left, FX panel on the right.
    Item {
        opacity: root.djCovered ? 0 : 1
        id: waveArea

        enabled: !root.playerMode

        // CDJ view with 4 decks: also over the lower deck panels (two fingers zoom there too).
        height: root.cdjView && root.fourDecks ? root.cdjPanelHeight + 2 + root.waveformHeight * 2
                                                : root.waveformHeight * 2
        // CDJ view: lies over the gap of the deck panels.
        z: root.cdjView ? 5 : 0

        anchors {
            left: parent.left
            right: parent.right
            top: topBar.bottom
            topMargin: root.cdjView ? root.cdjTitleHeight + 2 : 0
        }

        Repeater {
            model: root.deckCount

            Skin.WaveformDisplay {
                id: mainWave

                required property int index

                // A track that was not analysed has no beat grid and no waveform here (only the
                // PREPARATION mode on the computer analyses). Looked up a moment after loading: a
                // stored waveform comes a little later than the track.
                property bool notAnalysed: false

                Mixxx.ControlProxy {
                    id: waveLoaded

                    group: mainWave.group
                    key: "track_loaded"
                    onValueChanged: mainWave.notAnalysed = false
                }
                Timer {
                    interval: 1500
                    repeat: true
                    running: !Mixxx.Analysis.allowed && waveLoaded.value > 0 && mainWave.visible
                    onTriggered: mainWave.notAnalysed = Mixxx.Analysis.deckMissing(mainWave.group)
                }
                Text {
                    anchors.centerIn: parent
                    color: "#ff9a3c"
                    font.pixelSize: Math.max(11, Math.round(root.height * 0.018))
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    style: Text.Outline
                    styleColor: "#000000"
                    text: "NOT ANALYSED\nno beat grid or waveform – " + (Qt.platform.os === "android" ? "analyse it on the PC, then sync" : "analyse it in PREPARATION")
                    visible: mainWave.notAnalysed && !Mixxx.Analysis.allowed && waveLoaded.value > 0
                    z: 5
                }

                // No touches for the waveforms below UTILITY / ADVANCED SETTINGS.
                enabled: !root.advancedOpen && !root.utilityOpen
                // The waveform next to an open library redraws more slowly: browsing gets the time.
                frameRateOverride: root.browserOpen ? 20 : 0
                visible: !root.waveCovered(index)
                group: "[Channel" + (index + 1) + "]"
                // XDJ view: stacked, full width. CDJ view: side by side, full height.
                height: (root.cdjView ? root.waveformHeight * 2 - root.cdjLoopStrip : root.xdjSlotHeight) - root.beatMatchReserved
                width: root.waveWidth()
                x: root.waveX(index)
                y: root.waveY(index) + root.beatMatchReserved
            }
        }
        // Beat-matching aid: strokes at the beats of the other deck above each waveform.
        Repeater {
            // CDJ view only: no strip objects (and no control connections) in the XDJ view.
            model: root.cdjView ? root.deckCount : 0

            DJ.BeatMatchStrip {
                required property int index

                group: "[Channel" + (index + 1) + "]"
                isMaster: root.masterDeck === index + 1
                leftInset: root.hasLeftButton(index) ? root.sideButtonWidth : 0
                tagFont: Math.max(9, Math.round(root.width / 2 * 0.016))
                visible: !root.waveCovered(index) && (isMaster ? ownActive : otherActive)
                height: root.beatMatchHeight
                mode: root.beatMatchMode
                otherGroup: "[Channel" + root.beatMatchOther(index + 1) + "]"
                width: root.waveWidth()
                x: root.waveX(index)
                y: root.waveY(index)
            }
        }
        // CDJ view: the loop size chosen with BEAT LOOP at the bottom of each main waveform
        // (orange while a loop runs).
        Repeater {
            model: root.cdjView ? root.deckCount : 0

            Item {
                id: loopLabel

                required property int index

                height: loopLabelText.implicitHeight
                visible: !root.waveCovered(index) && loopLabelLoaded.value > 0
                width: root.waveWidth()
                x: root.waveX(index)
                y: root.waveY(index) + root.waveformHeight * 2 - root.cdjLoopStrip + Math.round((root.cdjLoopStrip - height) / 2)

                Mixxx.ControlProxy { id: loopLabelSize; group: "[Channel" + (loopLabel.index + 1) + "]"; key: "beatloop_size" }
                Mixxx.ControlProxy { id: loopLabelEnabled; group: "[Channel" + (loopLabel.index + 1) + "]"; key: "loop_enabled" }
                Mixxx.ControlProxy { id: loopLabelLoaded; group: "[Channel" + (loopLabel.index + 1) + "]"; key: "track_loaded" }
                Text {
                    id: loopLabelText

                    anchors.horizontalCenter: parent.horizontalCenter
                    color: loopLabelEnabled.value > 0 ? "#ff9a2e" : "#9a9a9a"
                    font.pixelSize: Math.max(11, Math.round(root.width / 2 * 0.02))
                    text: loopLabelSize.value === 0.25 ? "1/4" : (loopLabelSize.value === 0.5 ? "1/2" : String(loopLabelSize.value))
                }
            }
        }
        // CDJ view: the panels of BEAT LOOP / KEY SHIFT / BEAT JUMP over the top of a waveform.
        // XDJ view: only KEY SHIFT (arrow below the deck number), over the left half of the
        // waveform of the deck.
        Repeater {
            model: root.deckCount

            DJ.DeckPopup {
                required property int index

                group: "[Channel" + (index + 1) + "]"
                height: Math.round(Math.min(root.waveformHeight * 0.5, root.cdjView ? root.waveformHeight : root.xdjSlotHeight))
                keyCamelot: root.keyCamelot
                // The panels are created after this popup: they may not exist yet at the start.
                readonly property var panel: root.deckPanelAt(index)

                keyText: panel && panel.track ? panel.track.keyText : ""
                kind: root.popupOf(index + 1) || "LOOP"
                shiftedKey: panel ? panel.shiftedKey : ((text, semitones) => text)
                u: Math.round(root.cdjLayoutHeight / 14)
                visible: (root.cdjView ? root.popupOf(index + 1) !== "" : root.popupOf(index + 1) === "KEY")
                        && !root.waveCovered(index)
                // The side buttons (FILTER / JOGWHEEL left, DELAY / BRIGHTNESS right) keep their room.
                width: root.cdjHalfWidth - 1 - root.sideButtonWidth
                x: root.cdjView ? root.waveX(index) + (root.hasLeftButton(index) ? root.sideButtonWidth : 0)
                                : root.sideButtonWidth
                y: root.waveY(index)
                z: 6

                onActivity: root.popupActivity(index + 1)
            }
        }
        // Two fingers: spread = zoom in, pinch = zoom out. Only the deck whose waveform
        // lies under the fingers when they touch down is zoomed.
        PinchHandler {
            id: pinch

            property int deck: 0
            property real startZoom: 3

            enabled: !root.sideCovered(1) || !root.sideCovered(2)
            maximumPointCount: 2
            minimumPointCount: 2
            target: null

            property bool blocked: false

            onActiveChanged: {
                if (!active)
                    return;
                const p = centroid.position;
                blocked = root.browserOpen && root.browserSide === (p.x < waveArea.width / 2 ? 1 : 2);
                if (root.cdjView)
                    deck = (p.x < waveArea.width / 2 ? 0 : 1) + (root.fourDecks && p.y >= root.cdjPanelHeight + 2 ? 2 : 0);
                else
                    deck = Math.max(0, Math.min(root.deckCount - 1, Math.floor(p.y / root.xdjSlotHeight)));
                startZoom = [pinchZoom1, pinchZoom2, pinchZoom3, pinchZoom4][deck].value;
            }
            onActiveScaleChanged: {
                if (!active || blocked)
                    return;
                // Smaller zoom value = more detail (like the zoom buttons).
                const zoom = Math.max(AdvSettings.values.zoomMin, Math.min(AdvSettings.values.zoomMax, startZoom / activeScale));
                [pinchZoom1, pinchZoom2, pinchZoom3, pinchZoom4][deck].value = zoom;
            }
        }
    }
    // Color FX: the name of the selected one stands vertically at the left edge
    // of the upper waveform; tapping it opens the list.
    DJ.ColorFxButton {
        opacity: root.djCovered ? 0 : 1
        id: colorFxButton

        enabled: !root.sideCovered(1)
        height: root.sideButtonHeight
        width: Math.max(28, Math.round(root.width * 0.034))
        z: 20

        anchors {
            left: parent.left
            top: waveArea.top
        }
    }
    // JOGWHEEL: below the Color FX button, on the lower waveform.
    Rectangle {
        // While its window is open: orange frame and tint (like the chosen button of the top bar).
        border.color: jogwheelMenu.opened ? "#ff6a3d" : (jogTap.pressed ? "#1f8fe0" : "#4a4a4a")
        border.width: jogwheelMenu.opened ? 2 : 1
        color: jogwheelMenu.opened ? "#3a2016" : (jogTap.pressed ? "#3a3a3a" : "#202020")
        height: root.sideButtonHeight
        // solid: the waveform behind must not shine through
        enabled: !root.sideCovered(1)
        opacity: root.djCovered ? 0 : 1.0
        width: Math.max(28, Math.round(root.width * 0.034))
        z: 20

        anchors {
            left: parent.left
            top: waveArea.top
            topMargin: root.sideButtonPerDeck ? root.waveY(2) : root.waveformHeight
        }

        Text {
            anchors.centerIn: parent
            color: "#c0c0c0"
            elide: Text.ElideRight
            font.bold: true
            // Smaller on low screens (phones), so that the whole word fits.
            font.pixelSize: Math.round(Math.min(parent.width * 0.5, (parent.height - 8) / (text.length * 0.66)))
            horizontalAlignment: Text.AlignHCenter
            rotation: -90
            text: "JOGWHEEL"
            width: parent.height - 8
        }
        // MouseArea, not TapHandler: the tap must not reach the waveform below.
        MouseArea {
            id: jogTap

            anchors.fill: parent
            preventStealing: true

            onClicked: jogwheelMenu.openWindow()
            onWheel: wheel => wheel.accepted = true
        }
    }
    // The window lies next to the JOGWHEEL button (left edge of the lower waveform), as high
    // as the waveform (it must not cover the hotcues).
    DJ.JogwheelMenu {
        opacity: root.djCovered ? 0 : 1
        id: jogwheelMenu

        height: root.waveformHeight
        width: Math.round(Math.min(root.width * 0.46, 540))
        x: Math.max(28, Math.round(root.width * 0.034))
        y: waveArea.y + (root.sideButtonPerDeck ? root.waveY(2) : root.waveformHeight)
    }
    // BRIGHTNESS: below the Beat FX button, on the lower waveform (right edge).
    Rectangle {
        // While its window is open: orange frame and tint (like the chosen button of the top bar).
        border.color: brightnessMenu.opened ? "#ff6a3d" : (brightnessTap.pressed ? "#1f8fe0" : "#4a4a4a")
        border.width: brightnessMenu.opened ? 2 : 1
        color: brightnessMenu.opened ? "#3a2016" : (brightnessTap.pressed ? "#3a3a3a" : "#202020")
        height: root.sideButtonHeight
        // solid: the waveform behind must not shine through
        enabled: !root.sideCovered(2)
        opacity: root.djCovered ? 0 : 1.0
        width: Math.max(28, Math.round(root.width * 0.034))
        z: 20

        anchors {
            right: parent.right
            top: waveArea.top
            topMargin: root.sideButtonPerDeck ? root.waveY(3) : root.waveformHeight
        }

        Text {
            anchors.centerIn: parent
            color: "#c0c0c0"
            elide: Text.ElideRight
            font.bold: true
            // Smaller on low screens (phones), so that the whole word fits.
            font.pixelSize: Math.round(Math.min(parent.width * 0.5, (parent.height - 8) / (text.length * 0.66)))
            horizontalAlignment: Text.AlignHCenter
            rotation: -90
            text: "BRIGHTNESS"
            width: parent.height - 8
        }
        // MouseArea, not TapHandler: the tap must not reach the waveform below.
        MouseArea {
            id: brightnessTap

            anchors.fill: parent
            preventStealing: true

            onClicked: brightnessMenu.openWindow()
            onWheel: wheel => wheel.accepted = true
        }
    }
    // The window lies next to the BRIGHTNESS button.
    DJ.BrightnessMenu {
        opacity: root.djCovered ? 0 : 1
        id: brightnessMenu

        height: root.waveformHeight
        width: Math.round(Math.min(root.width * 0.36, 420))
        x: root.width - width - Math.max(28, Math.round(root.width * 0.034))
        y: waveArea.y + (root.sideButtonPerDeck ? root.waveY(3) : root.waveformHeight)
    }
    DJ.FxPresetBand {
        opacity: root.djCovered ? 0 : 1
        enabled: !root.sideCovered(1) && !root.sideCovered(2)
        height: root.hotcueHeight
        visible: root.fxPresetMode

        // XDJ view: below the waveforms; CDJ view: at the bottom edge of the screen.
        y: root.cdjView ? root.height - height : waveArea.y + waveArea.height + 2

        anchors {
            left: parent.left
            right: parent.right
        }
    }
    // Beat FX: the name of the selected one stands vertically at the right edge
    // of the upper waveform; the window with the settings lies over the button.
    DJ.BeatFxButton {
        opacity: root.djCovered ? 0 : 1
        id: beatFxButton

        enabled: !root.sideCovered(2)
        height: root.sideButtonHeight
        panelHeight: root.waveformHeight * 2
        panelWidth: Math.round(root.width * 0.2)
        presetMode: root.fxPresetMode
        width: Math.max(28, Math.round(root.width * 0.034))
        z: 20

        onPresetModeRequested: mode => root.fxPresetMode = mode

        anchors {
            right: parent.right
            top: waveArea.top
        }
    }
    // Hotcues of both decks in one row each (A..H side by side).
    Row {
        opacity: root.djCovered ? 0 : 1
        id: hotcueBand

        enabled: !root.playerMode

        height: root.hotcueHeight
        spacing: 2
        visible: !root.fxPresetMode && !root.xdjFour

        y: root.cdjView ? root.height - height : waveArea.y + waveArea.height + 2

        anchors {
            left: parent.left
            right: parent.right
        }

        Repeater {
            model: root.deckCount

            Row {
                id: deckHotcues

                required property int index

                // By its place on the screen (4 decks: 1 2 left, 3 4 right).
                enabled: !root.sideCovered(deckHotcues.x + deckHotcues.width / 2 < root.width / 2 ? 1 : 2)
                height: parent.height
                spacing: 2
                width: (parent.width - 2 * (root.deckCount - 1)) / root.deckCount

                Repeater {
                    model: 8

                    DJ.HotcueCell {
                        required property int index

                        group: "[Channel" + (deckHotcues.index + 1) + "]"
                        height: deckHotcues.height
                        hotcueNumber: index + 1
                        width: (deckHotcues.width - deckHotcues.spacing * 7) / 8
                    }
                }
            }
        }
    }
    Grid {
        opacity: root.djCovered ? 0 : 1
        id: deckRow

        enabled: !root.playerMode

        // XDJ view: from below the hotcues to the bottom edge. CDJ view: tall panels from the
        // top bar to the hotcues; the waveforms lie over their middle part. 4 decks: 2 x 2
        // (1 2 / 3 4), each panel half as high.
        readonly property real panelHeight: root.fourDecks ? (height - topPadding - rowSpacing) / 2 : height

        columns: 2
        height: root.cdjView ? (root.fourDecks ? root.cdjPanelHeight * 2 + 2 : root.cdjPanelHeight)
                             : root.xdjFour ? root.height - (waveArea.y + waveArea.height + 2) - 2
                                            : root.height - (hotcueBand.y + hotcueBand.height + 2) - 2
        columnSpacing: 2
        // XDJ view with 4 decks: room for the hotcue row above each panel.
        rowSpacing: root.xdjFour ? 2 + root.xdjFourHotcueHeight + 2 : 2
        topPadding: root.xdjFour ? root.xdjFourHotcueHeight + 2 : 0

        anchors {
            left: parent.left
            right: parent.right
            top: root.cdjView ? topBar.bottom : (root.xdjFour ? waveArea.bottom : hotcueBand.bottom)
            topMargin: 2
        }

        DJ.DeckPanel {
            id: deckPanel1

            enabled: !root.waveCovered(0)
            accent: "#27a8e0"
            cdjGap: root.cdjView ? root.cdjGap : 0
            cdjLowerHeight: root.cdjLowerHeight
            deckNumber: 1
            controllerActive: root.fourDecks && root.loadOpensLibrary &&
                    (deckLeft.value === 1 || deckRight.value === 1)
            openPopup: root.popup1
            group: "[Channel1]"
            height: deckRow.panelHeight
            layoutHeight: root.cdjView ? root.cdjLayoutHeight : height
            keyCamelot: root.keyCamelot
            isMaster: root.masterDeck === 1
            quantizeBeat: root.quantizeBeat
            showRemain: root.showRemain
            width: (parent.width - 2) / 2

            onInfoRequested: root.infoDeck = 1
            onMasterRequested: root.setMaster(1)
            onPopupRequested: kind => root.togglePopup(1, kind)
            onTimeModeToggled: root.showRemain = !root.showRemain
        }
        DJ.DeckPanel {
            id: deckPanel2

            enabled: !root.waveCovered(1)
            accent: "#e0a027"
            cdjGap: root.cdjView ? root.cdjGap : 0
            cdjLowerHeight: root.cdjLowerHeight
            deckNumber: 2
            controllerActive: root.fourDecks && root.loadOpensLibrary &&
                    (deckLeft.value === 2 || deckRight.value === 2)
            openPopup: root.popup2
            group: "[Channel2]"
            height: deckRow.panelHeight
            layoutHeight: root.cdjView ? root.cdjLayoutHeight : height
            isMaster: root.masterDeck === 2
            keyCamelot: root.keyCamelot
            quantizeBeat: root.quantizeBeat
            showRemain: root.showRemain
            width: (parent.width - 2) / 2

            onInfoRequested: root.infoDeck = 2
            onMasterRequested: root.setMaster(2)
            onPopupRequested: kind => root.togglePopup(2, kind)
            onTimeModeToggled: root.showRemain = !root.showRemain
        }
        DJ.DeckPanel {
            id: deckPanel3

            enabled: !root.waveCovered(2)
            accent: "#3ccf6e"
            cdjGap: root.cdjView ? root.cdjGap : 0
            cdjLowerHeight: root.cdjLowerHeight
            deckNumber: 3
            controllerActive: root.fourDecks && root.loadOpensLibrary &&
                    (deckLeft.value === 3 || deckRight.value === 3)
            openPopup: root.popup3
            group: "[Channel3]"
            height: deckRow.panelHeight
            layoutHeight: root.cdjView ? root.cdjLayoutHeight : height
            isMaster: root.masterDeck === 3
            keyCamelot: root.keyCamelot
            quantizeBeat: root.quantizeBeat
            showRemain: root.showRemain
            visible: root.fourDecks
            width: (parent.width - 2) / 2

            onInfoRequested: root.infoDeck = 3
            onMasterRequested: root.setMaster(3)
            onPopupRequested: kind => root.togglePopup(3, kind)
            onTimeModeToggled: root.showRemain = !root.showRemain
        }
        DJ.DeckPanel {
            id: deckPanel4

            enabled: !root.waveCovered(3)
            accent: "#e0506e"
            cdjGap: root.cdjView ? root.cdjGap : 0
            cdjLowerHeight: root.cdjLowerHeight
            deckNumber: 4
            controllerActive: root.fourDecks && root.loadOpensLibrary &&
                    (deckLeft.value === 4 || deckRight.value === 4)
            openPopup: root.popup4
            group: "[Channel4]"
            height: deckRow.panelHeight
            layoutHeight: root.cdjView ? root.cdjLayoutHeight : height
            isMaster: root.masterDeck === 4
            keyCamelot: root.keyCamelot
            quantizeBeat: root.quantizeBeat
            showRemain: root.showRemain
            visible: root.fourDecks
            width: (parent.width - 2) / 2

            onInfoRequested: root.infoDeck = 4
            onMasterRequested: root.setMaster(4)
            onPopupRequested: kind => root.togglePopup(4, kind)
            onTimeModeToggled: root.showRemain = !root.showRemain
        }
    }
    // XDJ view with 4 decks: the hotcues A..H of each deck right above its panel.
    Repeater {
        model: root.xdjFour && !root.fxPresetMode ? 4 : 0

        Row {
            id: deckHotcueRow
            opacity: root.djCovered ? 0 : 1

            required property int index

            enabled: !root.waveCovered(deckHotcueRow.index)
            height: root.xdjFourHotcueHeight
            spacing: 2
            width: (deckRow.width - 2) / 2
            x: deckRow.x + (index % 2) * (width + 2)
            y: deckRow.y + Math.floor(index / 2) * (root.xdjFourHotcueHeight + 2 + deckRow.panelHeight + 2)

            Repeater {
                model: 8

                DJ.HotcueCell {
                    required property int index

                    group: "[Channel" + (deckHotcueRow.index + 1) + "]"
                    height: deckHotcueRow.height
                    hotcueNumber: index + 1
                    width: (deckHotcueRow.width - deckHotcueRow.spacing * 7) / 8
                }
            }
        }
    }
    DJ.UtilityMenu {
        opacity: root.djCovered ? 0 : 1
        id: utilityMenu

        autoCue: root.autoCue
        beatMatchMode: root.beatMatchMode
        cdjView: root.cdjView
        fourDecks: root.fourDecks
        keyCamelot: root.keyCamelot
        matchKeys: root.matchKeys
        quantizeBeat: root.quantizeBeat
        showRemain: root.showRemain
        visible: root.utilityOpen
        // Above the side buttons (z 20) of the waveforms.
        z: 30

        onAutoCueSelected: on => root.autoCue = on
        onCdjViewSelected: on => root.cdjView = on
        onFourDecksSelected: on => root.fourDecks = on
        onBeatMatchModeSelected: mode => root.beatMatchMode = mode
        onKeyCamelotSelected: camelot => root.keyCamelot = camelot
        onMatchKeysSelected: on => root.matchKeys = on
        onQuantizeBeatSelected: beat => root.quantizeBeat = beat
        onShowRemainSelected: remain => root.showRemain = remain
        onAdvancedRequested: root.advancedOpen = true
        onModeRequested: mode => {
            root.utilityOpen = false;
            AdvSettings.playerMode = mode !== "dj";
            if (mode !== "dj")
                AdvSettings.prepMode = mode === "prep";
        }

        anchors {
            bottom: parent.bottom
            left: parent.left
            right: parent.right
            top: topBar.bottom
        }
    }
    // ADVANCED SETTINGS (from UTILITY): over the utility menu.
    DJ.AdvancedSettings {
        opacity: root.djCovered ? 0 : 1
        visible: root.advancedOpen
        z: 35

        onCloseRequested: root.advancedOpen = false

        anchors {
            bottom: parent.bottom
            left: parent.left
            right: parent.right
            top: topBar.bottom
        }
    }
}
