import Mixxx 1.0 as Mixxx
import QtQuick

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode on the computer: one track as a row of the table (#, title, artist, album,
// year, BPM, key, time, rating, comment; chosen by a right click on the column names). The
// columns come from PlayerView.columns(width), the same
// for the header and every row. `header`: the row of column names.
Item {
    id: row

    required property var player
    property var info: ({})
    property int number: 0
    property bool isCurrent: false
    property bool here: true
    property bool header: false
    // History: when it was heard (in place of the album).
    property string extra: ""
    property bool hovered: false

    readonly property var cols: player.columns(width)
    readonly property real f: player.lf
    readonly property string keyText: header ? "Key" : player.keyTextOf(info)
    readonly property bool keyMatch: !header && player.showKeys && player.currentKey !== "" && !isCurrent && player.keysMatch(keyText, player.currentKey)
    readonly property real bpm: header ? 0 : Number(info.bpm || 0)
    readonly property int stars: header ? 0 : (Mixxx.TrackNotes.revision >= 0 && here ? player.ratingOf(info) : (info.rating || 0))
    readonly property color mainColor: header ? "#8a8a94" : (isCurrent ? player.accent : "#f2f2f5")
    readonly property color dimColor: header ? "#8a8a94" : (isCurrent ? Qt.lighter(player.accent, 1.25) : "#a6a6b0")
    readonly property real textSize: Math.round(f * (header ? 0.68 : 0.78))

    component Cell: Text {
        property real cellX: 0
        property real cellWidth: 0

        anchors.verticalCenter: parent.verticalCenter
        color: row.dimColor
        elide: Text.ElideRight
        font.pixelSize: row.textSize
        font.letterSpacing: row.header ? 0.6 : 0
        width: cellWidth
        x: cellX
    }

    // Number, or a speaker for the current track.
    Cell {
        cellWidth: row.cols.num
        cellX: row.cols.numX
        horizontalAlignment: Text.AlignRight
        rightPadding: Math.round(row.player.lu * 0.6)
        text: row.header ? "#" : (row.isCurrent ? (row.player.playing ? "▶" : "❚❚") : String(row.number))
        color: row.isCurrent ? row.player.accent : (row.header ? row.dimColor : "#6e6e78")
    }
    Cell {
        cellWidth: row.cols.title
        cellX: row.cols.titleX
        color: row.mainColor
        font.weight: row.header ? Font.Normal : (row.isCurrent ? Font.DemiBold : Font.Normal)
        text: row.header ? "TITLE" : row.player.fieldOf(row.info, "title")
    }
    Cell {
        cellWidth: row.cols.artist
        cellX: row.cols.artistX
        text: row.header ? "ARTIST" : row.player.fieldOf(row.info, "artist")
        visible: row.cols.artist > 0
    }
    Cell {
        cellWidth: row.cols.album
        cellX: row.cols.albumX
        text: row.header ? (row.extra !== "" ? "PLAYED" : "ALBUM") : (row.extra !== "" ? row.extra : row.player.fieldOf(row.info, "album"))
        visible: row.cols.album > 0
    }
    Cell {
        cellWidth: row.cols.genre
        cellX: row.cols.genreX
        text: row.header ? "GENRE" : row.player.fieldOf(row.info, "genre")
        visible: row.cols.genre > 0
    }
    Cell {
        cellWidth: row.cols.bpm
        cellX: row.cols.bpmX
        horizontalAlignment: Text.AlignRight
        rightPadding: Math.round(row.player.lu * 0.6)
        text: row.header ? "BPM" : (row.bpm > 0 ? String(Math.round(row.bpm)) : "")
        visible: row.cols.bpm > 0
    }
    Cell {
        cellWidth: row.cols.year
        cellX: row.cols.yearX
        text: row.header ? "YEAR" : String(row.info.year || "")
        visible: row.cols.year > 0
    }
    // The key: matching the current track (settings: matching keys) highlighted.
    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        color: row.keyMatch ? Qt.rgba(0.37, 0.83, 0.55, 0.18) : "transparent"
        height: Math.round(row.player.lu * 1.3)
        radius: Math.round(row.player.lu * 0.25)
        visible: row.cols.key > 0
        width: Math.max(0, row.cols.key - Math.round(row.player.lu * 0.4))
        x: row.cols.keyX

        Text {
            anchors.centerIn: parent
            color: row.keyMatch ? "#6ee59c" : row.dimColor
            font.letterSpacing: row.header ? 0.6 : 0
            font.pixelSize: row.textSize
            font.weight: row.keyMatch ? Font.Bold : Font.Normal
            text: row.header ? "KEY" : row.keyText
        }
    }
    Cell {
        cellWidth: row.cols.time
        cellX: row.cols.timeX
        horizontalAlignment: Text.AlignRight
        rightPadding: Math.round(row.player.lu * 0.8)
        text: row.header ? "TIME" : (row.info.duration > 0 ? row.player.timeText(row.info.duration) : "")
        visible: row.cols.time > 0
    }
    Cell {
        cellWidth: row.cols.rating
        cellX: row.cols.ratingX
        color: row.header ? row.dimColor : row.player.accent
        font.pixelSize: row.header ? row.textSize : Math.round(row.f * 0.62)
        text: row.header ? "RATING" : (row.stars > 0 ? "★".repeat(row.stars) : "")
        visible: row.cols.rating > 0
    }
    Cell {
        cellWidth: row.cols.comment
        cellX: row.cols.commentX
        text: row.header ? "COMMENT" : row.player.fieldOf(row.info, "comment")
        visible: row.cols.comment > 0
    }
}
