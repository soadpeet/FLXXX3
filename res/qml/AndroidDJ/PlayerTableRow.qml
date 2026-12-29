import Mixxx 1.0 as Mixxx
import QtQuick
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode on the computer: one track as a row of the table (#, title, waveform, artist, album,
// year, BPM, key, time, rating, dates, comment; chosen by a right click on the column names). The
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

    // Every column alike: text from the left, the same inset in the header and the rows (room
    // for the grip at the edge), cut with "…" before the next column.
    readonly property real padL: Math.round(player.u * 0.6)
    readonly property real padR: Math.round(player.u * 0.5)

    // Header: the name with an arrow when the list is sorted by this column.
    function sortedBy(column) {
        return row.header && row.extra === "" && row.player.pcSource && row.player.sortColumn === column;
    }
    function head(column, name) {
        return row.sortedBy(column) ? name + (row.player.sortDescending ? " ▼" : " ▲") : name;
    }

    component Cell: Text {
        property string column: ""

        anchors.verticalCenter: parent.verticalCenter
        color: row.sortedBy(column) ? row.player.accent : row.dimColor
        elide: Text.ElideRight
        font.letterSpacing: row.header ? 0.6 : 0
        font.pixelSize: row.textSize
        leftPadding: row.padL
        rightPadding: row.padR
        visible: row.cols[column] > 0
        width: row.cols[column] || 0
        x: row.cols[column + "X"] || 0
    }

    // Number, or a speaker for the current track.
    Text {
        anchors.verticalCenter: parent.verticalCenter
        color: row.isCurrent || row.sortedBy("") ? row.player.accent : (row.header ? row.dimColor : "#6e6e78")
        font.pixelSize: row.textSize
        horizontalAlignment: Text.AlignRight
        rightPadding: Math.round(row.player.u * 0.2)
        text: row.header ? (row.sortedBy("") ? "# ▲" : "#") : String(row.number)
        visible: row.header || !row.isCurrent
        width: row.cols.num
        x: row.cols.numX
    }
    // Drawn, so that play and pause have the same size (the characters do not).
    DJ.PlayerIcon {
        anchors.verticalCenter: parent.verticalCenter
        color: row.player.accent
        height: Math.round(row.f * 0.85)
        name: row.player.playing ? "play" : "pause"
        visible: !row.header && row.isCurrent
        width: height
        x: row.cols.numX + row.cols.num - width - Math.round(row.player.u * 0.1)
    }
    // The whole track as a small waveform with its hot cues and memory cues.
    Cell {
        column: "waveform"
        text: row.header ? "WAVEFORM" : ""
    }
    Loader {
        active: !row.header && row.visible && row.here && row.cols.waveform > 0
        height: Math.round(row.height * 0.84)
        width: Math.max(0, row.cols.waveform - row.padL - row.padR)
        x: row.cols.waveformX + row.padL
        y: Math.round((row.height - height) / 2)

        sourceComponent: DJ.PlayerWave {
            info: row.info
            player: row.player
            rowNumber: row.number
            view: row.parent ? row.parent.ListView.view : null
        }
    }
    // Not analysed yet (PREPARATION mode: "Analyse").
    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        color: "transparent"
        border.color: "#ff9a3c"
        border.width: Math.max(1, Math.round(height * 0.2))
        height: Math.round(row.player.u * 0.45)
        radius: height / 2
        visible: !row.header && row.here && row.player.prep && !!row.info.unanalysed
        width: height
        x: row.cols.numX + Math.round(row.player.u * 0.15)
    }
    // Only in the tag view (PREPARATION).
    Cell {
        column: "file"
        text: row.header ? row.head("file", "FILE NAME") : row.cols.file > 0 ? row.player.fileNameOf(row.info.url) : ""
    }
    Cell {
        column: "title"
        color: row.sortedBy("title") ? row.player.accent : row.mainColor
        font.weight: row.header ? Font.Normal : (row.isCurrent ? Font.DemiBold : Font.Normal)
        text: row.header ? row.head("title", "TITLE") : row.player.fieldOf(row.info, "title")
    }
    Cell {
        column: "artist"
        text: row.header ? row.head("artist", "ARTIST") : row.player.fieldOf(row.info, "artist")
    }
    Cell {
        column: "album"
        text: row.header ? (row.extra !== "" ? "PLAYED" : row.head("album", "ALBUM")) : (row.extra !== "" ? row.extra : row.player.fieldOf(row.info, "album"))
    }
    Cell {
        column: "genre"
        text: row.header ? row.head("genre", "GENRE") : row.player.fieldOf(row.info, "genre")
    }
    Cell {
        column: "year"
        text: row.header ? row.head("year", "YEAR") : row.player.fieldOf(row.info, "year")
    }
    // In a narrow column the number gets smaller instead of losing its decimals.
    Cell {
        column: "bpm"
        fontSizeMode: row.header ? Text.FixedSize : Text.HorizontalFit
        minimumPixelSize: Math.round(row.textSize * 0.6)
        text: row.header ? row.head("bpm", "BPM") : (row.bpm > 0 ? row.bpm.toFixed(2) : "")
    }
    // The key: matching the current track (settings: matching keys) highlighted.
    Item {
        height: row.height
        visible: row.cols.key > 0
        width: row.cols.key
        x: row.cols.keyX

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            color: row.keyMatch ? Qt.rgba(0.37, 0.83, 0.55, 0.18) : "transparent"
            height: Math.round(row.player.lu * 1.3)
            radius: Math.round(row.player.lu * 0.25)
            visible: !row.header
            width: keyLabel.implicitWidth + 2 * Math.round(row.player.u * 0.3)
            x: row.padL - Math.round(row.player.u * 0.3)
        }
        Text {
            id: keyLabel

            anchors.verticalCenter: parent.verticalCenter
            color: row.sortedBy("key") ? row.player.accent : (row.keyMatch ? "#6ee59c" : row.dimColor)
            elide: Text.ElideRight
            font.letterSpacing: row.header ? 0.6 : 0
            font.pixelSize: row.textSize
            font.weight: row.keyMatch ? Font.Bold : Font.Normal
            text: row.header ? row.head("key", "KEY") : row.player.keyShownOf(row.info)
            width: Math.max(0, parent.width - row.padL - row.padR)
            x: row.padL
        }
    }
    Cell {
        column: "time"
        text: row.header ? row.head("time", "TIME") : (row.info.duration > 0 ? row.player.timeText(row.info.duration) : "")
    }
    // Rating: five stars, each in its own place (a click sets the number, the same again removes).
    Item {
        id: ratingCell

        property int hot: -1
        readonly property real starW: Math.max(1, Math.min(Math.round(row.f * 1.0), (row.cols.rating - row.padL - row.padR) / 5))

        height: row.height
        visible: row.cols.rating > 0
        width: row.cols.rating
        x: row.cols.ratingX

        Text {
            anchors.verticalCenter: parent.verticalCenter
            color: row.sortedBy("rating") ? row.player.accent : row.dimColor
            elide: Text.ElideRight
            font.letterSpacing: 0.6
            font.pixelSize: row.textSize
            text: row.head("rating", "RATING")
            visible: row.header
            width: Math.max(0, parent.width - row.padL - row.padR)
            x: row.padL
        }
        Row {
            id: starRow

            anchors.verticalCenter: parent.verticalCenter
            visible: !row.header
            x: row.padL

            Repeater {
                model: 5

                Item {
                    id: starSlot

                    required property int index

                    height: ratingCell.height
                    width: ratingCell.starW

                    Text {
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        color: ratingCell.hot >= 0 && starSlot.index <= ratingCell.hot ? Qt.lighter(row.player.accent, 1.3)
                            : (starSlot.index < row.stars ? row.player.accent : (ratingCell.hot >= 0 ? Qt.rgba(1, 1, 1, 0.16) : "transparent"))
                        font.pixelSize: Math.round(ratingCell.starW * 0.8)
                        text: "★"
                    }
                }
            }
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            enabled: !row.header && row.here && row.cols.rating > 0
            hoverEnabled: true
            onClicked: mouse => row.player.setRatingFor(row.info, Math.max(0, Math.min(4, Math.floor((mouse.x - row.padL) / ratingCell.starW))) + 1)
            onExited: ratingCell.hot = -1
            onPositionChanged: mouse => ratingCell.hot = Math.max(0, Math.min(4, Math.floor((mouse.x - row.padL) / ratingCell.starW)))
        }
    }
    // Into the library (rekordbox, or the first scan of FLXXX3), and the date of the file.
    Cell {
        column: "added"
        text: row.header ? row.head("added", "ADDED") : row.player.dateText(row.info.added)
    }
    Cell {
        column: "created"
        text: row.header ? row.head("created", "CREATED") : row.player.dateText(row.info.created)
    }
    Cell {
        column: "comment"
        text: row.header ? row.head("comment", "COMMENT") : row.player.fieldOf(row.info, "comment")
    }
}
