import Mixxx 1.0 as Mixxx
import QtQuick

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// A track of the library as a small waveform with its hot cues and memory cues (computer: a
// column of the table, phone: a strip below the title). Read in the background a moment after
// the row came to rest. PREPARATION on the computer: held = listen into the track from there.
Item {
    id: wave

    required property var player
    required property var info
    // The list the row is in (nothing is read while it moves).
    property var view: null
    property int rowNumber: 0
    property alias cueSize: overview.cueSize

    property var track: null
    readonly property string url: String(wave.info && wave.info.url || "")

    function show() {
        if (wave.url !== "" && Mixxx.PcSync.prepareListWave(wave.url, Number(wave.info.duration || 0)))
            wave.track = Mixxx.PcSync.listWave(wave.url);
    }
    Component.onCompleted: waveTimer.restart()
    onUrlChanged: {
        wave.track = null;
        waveTimer.restart();
    }

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        color: Qt.rgba(1, 1, 1, 0.1)
        height: 1
        visible: !wave.track
        width: parent.width
    }
    Mixxx.WaveformOverview {
        id: overview

        anchors.fill: parent
        channels: Mixxx.WaveformOverview.Channels.BothChannels
        cueSize: 0.38
        minuteMarkers: false
        normalized: true
        showCues: true
        stereo: false
        track: wave.track
    }
    Rectangle {
        color: "#ffffff"
        height: parent.height
        visible: previewArea.pressed && wave.player.previewActive
        width: 2
        x: Math.round((wave.player.previewPending ? wave.player.previewFrac : wave.player.previewPosition) * (parent.width - width))
    }
    MouseArea {
        id: previewArea

        acceptedButtons: Qt.LeftButton
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        enabled: wave.player.desktop && wave.player.prep && !!wave.track
        preventStealing: true
        visible: enabled
        onCanceled: wave.player.stopPreview()
        onPressed: mouse => {
            wave.player.clearSelection();
            wave.player.selectedUrl = wave.url;
            wave.player.previewRow(wave.url, mouse.x / width);
        }
        onReleased: wave.player.stopPreview()
        Component.onDestruction: {
            if (previewArea.pressed)
                wave.player.stopPreview();
        }
    }
    // A moment after the row came to rest: scrolling stays smooth.
    Timer {
        id: waveTimer

        interval: 80 + (wave.rowNumber % 10) * 15
        onTriggered: {
            if (wave.view && wave.view.moving)
                waveTimer.restart();
            else
                wave.show();
        }
    }
    Connections {
        // "" = all of them (after a sync).
        function onListCuesChanged(url) {
            if (url === "" || (wave.track && url.toLowerCase() === wave.url.toLowerCase()))
                waveTimer.restart();
        }
        function onListWaveReady(url) {
            if (url === wave.url)
                wave.show();
        }

        target: Mixxx.PcSync
    }
}
