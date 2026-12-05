import QtQuick

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode: the waveform sketch of the current track as a small seek bar (bar at the
// bottom on the computer, mini player on the phone). Bars from the bottom, the played part
// in the accent colour; a click / drag seeks. Without a sketch yet: a thin line.
Item {
    id: wave

    required property var player
    property var levels: []
    property real position: 0
    property bool active: true
    // false: only shows the position (a tap goes to what is below).
    property bool interactive: true
    property color playedColor: player.accent
    property color restColor: "#5c5c66"
    signal seek(real position)

    readonly property real played: Math.max(0, Math.min(1, position))

    onLevelsChanged: {
        restCanvas.requestPaint();
        playedCanvas.requestPaint();
    }

    component Bars: Canvas {
        property color barColor: "#ffffff"

        onPaint: {
            const ctx = getContext("2d");
            ctx.reset();
            const levels = wave.levels;
            const n = levels.length;
            if (n === 0)
                return;
            ctx.fillStyle = barColor;
            const w = width / n;
            for (let i = 0; i < n; ++i) {
                const h = Math.max(1.5, levels[i] * height);
                ctx.fillRect(i * w, height - h, Math.max(1, w * 0.62), h);
            }
        }
        onHeightChanged: requestPaint()
        onWidthChanged: requestPaint()
    }

    // No sketch (yet): a line.
    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        color: Qt.rgba(1, 1, 1, 0.14)
        height: 3
        radius: 1.5
        visible: wave.levels.length === 0
        width: parent.width

        Rectangle {
            color: wave.playedColor
            height: parent.height
            radius: height / 2
            width: wave.active ? parent.width * wave.played : 0
        }
    }
    Bars {
        id: restCanvas

        anchors.fill: parent
        barColor: wave.restColor
        visible: wave.levels.length > 0
    }
    Item {
        clip: true
        height: parent.height
        visible: wave.levels.length > 0
        width: wave.active ? Math.round(parent.width * wave.played) : 0

        Bars {
            id: playedCanvas

            barColor: wave.playedColor
            height: restCanvas.height
            width: restCanvas.width
        }
    }
    // Where the track is now.
    Rectangle {
        color: "#ffffff"
        height: parent.height
        opacity: 0.85
        visible: wave.active && wave.levels.length > 0
        width: Math.max(1, Math.round(wave.player.u * 0.08))
        x: Math.round(parent.width * wave.played)
    }
    HoverHandler {
        cursorShape: wave.active && wave.interactive ? Qt.PointingHandCursor : Qt.ArrowCursor
        enabled: wave.interactive
    }
    MouseArea {
        anchors.fill: parent
        enabled: wave.active && wave.interactive
        preventStealing: true

        onPositionChanged: mouse => {
            if (pressed)
                wave.seek(Math.max(0, Math.min(1, mouse.x / width)));
        }
        onPressed: mouse => wave.seek(Math.max(0, Math.min(1, mouse.x / width)))
    }
}
