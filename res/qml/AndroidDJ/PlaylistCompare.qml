import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER and PREPARATION: which songs are in more than one of the chosen playlists. First the
// playlists are ticked, then every song that is in at least two of them shows with its
// playlists. A tap on a playlist marks the song to be taken out of it; "Remove" does it (the
// files and the other playlists stay).
Popup {
    id: compare

    // The PlayerView (colours, units).
    required property var player
    readonly property real u: player.u * (player.desktop ? 0.85 : 1)
    readonly property real f: player.f * (player.desktop ? 0.85 : 1)
    property bool results: false
    // Built when it opens: a write to rekordbox must not move the list under the finger.
    property var lists: []
    property var ticked: ({}) // playlist id -> true
    readonly property var chosen: lists.filter(l => !l.folder && !!compare.ticked[l.id])
    property var songs: [] // { id, title, artist, inside: [playlist id] }
    property bool onlyAll: false
    readonly property var shown: onlyAll ? songs.filter(s => s.inside.length === chosen.length) : songs
    property var marks: ({}) // playlist id + "\n" + track id -> true
    readonly property int markCount: Object.keys(marks).length
    property bool armed: false
    property string message: ""

    function openFor(id) {
        compare.lists = Mixxx.PcSync.playlistList();
        const t = {};
        if (id)
            t[id] = true;
        compare.ticked = t;
        compare.results = false;
        compare.message = "";
        compare.open();
        chooseList.positionViewAtBeginning();
        const i = compare.lists.findIndex(l => l.id === id);
        if (i >= 0)
            chooseList.positionViewAtIndex(i, ListView.Center);
    }
    // One step back (BACK key): true when it stays open.
    function back() {
        if (!compare.results)
            return false;
        compare.results = false;
        return true;
    }
    function toggle(id) {
        const t = Object.assign({}, compare.ticked);
        if (t[id])
            delete t[id];
        else
            t[id] = true;
        compare.ticked = t;
    }
    function nameOf(id) {
        const l = compare.lists.find(x => x.id === id);
        return l ? l.name : "";
    }
    function find() {
        const byId = {};
        for (const list of compare.chosen) {
            for (const t of Mixxx.PcSync.playlistTracks("id:" + list.id)) {
                const id = String(t.id || "");
                // ("ph:": files only this device has, they are in no playlist.)
                if (id === "" || id.startsWith("ph:"))
                    continue;
                if (!byId[id])
                    byId[id] = { id: id, title: t.title, artist: t.artist, url: String(t.url || ""), info: t, inside: [] };
                if (byId[id].inside.indexOf(list.id) < 0)
                    byId[id].inside.push(list.id);
            }
        }
        compare.marks = {};
        compare.armed = false;
        compare.songs = Object.values(byId).filter(s => s.inside.length > 1)
            .sort((a, b) => b.inside.length - a.inside.length || String(a.title).localeCompare(String(b.title)));
        if (!compare.songs.some(s => s.inside.length === compare.chosen.length))
            compare.onlyAll = false;
    }
    function show() {
        compare.onlyAll = false;
        compare.message = "";
        compare.find();
        compare.results = true;
        songList.positionViewAtBeginning();
    }
    // A song of the list plays (PREPARATION: on the deck); the list is the queue. The same one
    // again: pause / on.
    readonly property string playingUrl: player.current ? String(player.current.url) : ""
    function play(song) {
        if (song.url === "")
            return;
        if (song.url === compare.playingUrl) {
            player.togglePlay();
            return;
        }
        const list = [];
        let start = -1;
        for (const s of compare.shown) {
            if (s.url === "")
                continue;
            if (s.id === song.id)
                start = list.length;
            list.push({ url: s.url, info: Object.assign({}, s.info, { url: s.url }), row: -1 });
        }
        if (start < 0)
            return;
        player.setList(list, start);
        player.startedUrl = song.url;
        player.playIndex(start, false, true);
    }
    function mark(listId, trackId) {
        const m = Object.assign({}, compare.marks);
        const key = listId + "\n" + trackId;
        if (m[key])
            delete m[key];
        else
            m[key] = true;
        compare.marks = m;
        compare.armed = false;
    }
    // Every song that is shown stays only in this playlist (songs that are not in it: unchanged).
    function keepOnly(listId) {
        const m = {};
        for (const s of compare.shown) {
            if (s.inside.indexOf(listId) < 0)
                continue;
            for (const other of s.inside) {
                if (other !== listId)
                    m[other + "\n" + s.id] = true;
            }
        }
        compare.marks = m;
        compare.armed = false;
    }
    function removeMarked() {
        if (!compare.armed) {
            compare.armed = true;
            return;
        }
        const byList = {};
        for (const key of Object.keys(compare.marks)) {
            const cut = key.indexOf("\n");
            const list = key.slice(0, cut);
            (byList[list] = byList[list] || []).push(key.slice(cut + 1));
        }
        let n = 0;
        for (const list of Object.keys(byList))
            n += Mixxx.PcSync.removeTracksFromPlaylist(list, byList[list]);
        const y = songList.contentY;
        compare.find();
        songList.forceLayout();
        songList.contentY = Math.max(songList.originY, Math.min(y, songList.originY + songList.contentHeight - songList.height));
        compare.message = "Removed: " + n;
    }

    closePolicy: Popup.CloseOnEscape
    focus: true
    height: parent ? Math.min(parent.height - (player.desktop ? 4 * u : 2 * u + player.popupNavInset), u * 48) : 600
    modal: true
    padding: Math.round(u * 0.9)
    parent: Overlay.overlay
    width: parent ? Math.min(parent.width - u, u * (player.desktop ? 46 : 34)) : 400
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - (player.desktop ? 0 : player.popupNavInset) - height) / 2) : 0

    background: Rectangle {
        color: "#22222a"
        radius: Math.round(compare.u * 0.9)

        MouseArea {
            acceptedButtons: Qt.AllButtons
            anchors.fill: parent
        }
    }
    Overlay.modal: Rectangle {
        color: "#b0000000"
    }

    component Pill: Rectangle {
        id: pill

        property string text: ""
        property bool main: false
        property bool danger: false
        signal clicked

        border.color: pill.danger ? "#ff6b6b" : "#44444f"
        border.width: pill.main ? 0 : 1
        color: pill.main ? (pillArea.pressed ? Qt.darker(compare.player.accent, 1.2) : compare.player.accent)
                         : pill.danger ? (pillArea.pressed ? "#7a2630" : "#5a1d24") : (pillArea.pressed || pillArea.containsMouse ? "#3a3a46" : "#2a2a32")
        height: Math.round(compare.u * 2.4)
        opacity: enabled ? 1 : 0.35
        radius: height / 2
        width: pillText.implicitWidth + Math.round(compare.u * 1.9)

        Text {
            id: pillText

            anchors.centerIn: parent
            color: pill.main ? "#111111" : pill.danger ? "#ffd0d5" : "#e0e0e6"
            font.pixelSize: Math.round(compare.f * 0.85)
            font.weight: pill.main ? Font.DemiBold : Font.Medium
            text: pill.text
        }
        MouseArea {
            id: pillArea

            anchors.fill: parent
            hoverEnabled: compare.player.desktop
            onClicked: pill.clicked()
        }
    }
    component Bar: ScrollBar {
        anchors.right: parent ? parent.right : undefined
        policy: ScrollBar.AsNeeded
        width: Math.round(compare.u * 0.5)

        contentItem: Rectangle {
            color: Qt.rgba(1, 1, 1, 0.35)
            radius: width / 2
        }
    }

    contentItem: Item {
        Column {
            id: head

            spacing: Math.round(compare.u * 0.4)
            width: parent.width

            Text {
                color: "#ffffff"
                font.pixelSize: Math.round(compare.f * 1.15)
                font.weight: Font.DemiBold
                text: "Compare playlists"
            }
            Text {
                color: compare.player.textDim
                font.pixelSize: Math.round(compare.f * 0.78)
                text: !compare.results ? "Choose two or more playlists."
                    : compare.songs.length === 0 ? "No song is in more than one of these " + compare.chosen.length + " playlists."
                    : compare.songs.length + (compare.songs.length === 1 ? " song is" : " songs are") + " in more than one of these " + compare.chosen.length + " playlists."
                      + (Mixxx.PcSync.playlistsEditable ? " Tap a playlist below a song to take the song out of it." : "")
                width: parent.width
                wrapMode: Text.Wrap
            }
            Pill {
                main: compare.onlyAll
                text: "In all " + compare.chosen.length + "  " + compare.songs.filter(s => s.inside.length === compare.chosen.length).length
                visible: compare.results && compare.chosen.length > 2 && compare.songs.some(s => s.inside.length === compare.chosen.length)
                onClicked: {
                    compare.onlyAll = !compare.onlyAll;
                    compare.marks = {};
                    compare.armed = false;
                    songList.positionViewAtBeginning();
                }
            }
            // All songs at once: marks every other playlist. One line, to push sideways.
            Text {
                color: compare.player.textDim
                font.pixelSize: Math.round(compare.f * 0.78)
                text: "Keep them only in:"
                visible: keepRow.visible
            }
            ListView {
                id: keepRow

                boundsBehavior: Flickable.StopAtBounds
                clip: true
                height: Math.round(compare.u * 2.4)
                model: visible ? compare.chosen.filter(l => compare.shown.some(s => s.inside.indexOf(l.id) >= 0)) : []
                orientation: ListView.Horizontal
                spacing: Math.round(compare.u * 0.4)
                visible: compare.results && compare.songs.length > 0 && Mixxx.PcSync.playlistsEditable
                width: parent.width

                WheelHandler {
                    onWheel: event => keepRow.contentX = Math.max(0, Math.min(keepRow.contentWidth - keepRow.width, keepRow.contentX - event.angleDelta.y))
                }
                delegate: Pill {
                    required property var modelData

                    text: modelData.name
                    onClicked: compare.keepOnly(modelData.id)
                }
            }
        }

        // ---- which playlists ----
        ListView {
            id: chooseList

            boundsBehavior: Flickable.StopAtBounds
            clip: true
            model: compare.lists
            visible: !compare.results

            ScrollBar.vertical: Bar {}

            anchors {
                bottom: foot.top
                bottomMargin: Math.round(compare.u * 0.6)
                left: parent.left
                right: parent.right
                top: head.bottom
                topMargin: Math.round(compare.u * 0.6)
            }
            delegate: Rectangle {
                id: listRow

                required property var modelData
                readonly property bool on: !!compare.ticked[modelData.id]

                color: listArea.pressed && !modelData.folder ? "#33333d" : on ? Qt.rgba(1, 0.48, 0.1, 0.14) : "transparent"
                height: Math.round(compare.u * (modelData.folder ? 2.1 : compare.player.desktop ? 2.3 : 2.9))
                radius: Math.round(compare.u * 0.4)
                width: ListView.view.width - Math.round(compare.u * 0.7)

                Rectangle {
                    id: tick

                    anchors.verticalCenter: parent.verticalCenter
                    border.color: listRow.on ? compare.player.accent : "#6a6a76"
                    border.width: Math.max(1, Math.round(compare.u * 0.1))
                    color: listRow.on ? compare.player.accent : "transparent"
                    height: Math.round(compare.u * 1.4)
                    radius: Math.round(compare.u * 0.3)
                    visible: !listRow.modelData.folder
                    width: height
                    x: Math.round(compare.u * (0.5 + listRow.modelData.depth * 1.2))

                    DJ.PlayerIcon {
                        anchors.centerIn: parent
                        color: "#111111"
                        height: Math.round(parent.height * 0.75)
                        name: "check"
                        visible: listRow.on
                        width: height
                    }
                }
                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: listRow.modelData.folder ? Math.round(compare.u * (0.5 + listRow.modelData.depth * 1.2)) : tick.x + tick.width + Math.round(compare.u * 0.7)
                    anchors.right: countText.left
                    anchors.rightMargin: Math.round(compare.u * 0.5)
                    anchors.verticalCenter: parent.verticalCenter
                    color: listRow.modelData.folder ? compare.player.textDim : compare.player.textMain
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(compare.f * (listRow.modelData.folder ? 0.78 : 0.95))
                    font.weight: listRow.modelData.folder ? Font.DemiBold : Font.Normal
                    text: listRow.modelData.name
                }
                Text {
                    id: countText

                    anchors.right: parent.right
                    anchors.rightMargin: Math.round(compare.u * 0.9)
                    anchors.verticalCenter: parent.verticalCenter
                    color: compare.player.textDim
                    font.pixelSize: Math.round(compare.f * 0.78)
                    text: listRow.modelData.folder ? "" : listRow.modelData.count
                }
                MouseArea {
                    id: listArea

                    anchors.fill: parent
                    enabled: !listRow.modelData.folder
                    onClicked: compare.toggle(listRow.modelData.id)
                }
            }
        }

        // ---- the songs ----
        ListView {
            id: songList

            boundsBehavior: Flickable.StopAtBounds
            clip: true
            model: compare.shown
            visible: compare.results

            ScrollBar.vertical: Bar {}

            anchors {
                bottom: foot.top
                bottomMargin: Math.round(compare.u * 0.6)
                left: parent.left
                right: parent.right
                top: head.bottom
                topMargin: Math.round(compare.u * 0.6)
            }
            delegate: Item {
                id: songRow

                required property var modelData
                readonly property bool current: modelData.url !== "" && modelData.url === compare.playingUrl

                height: songColumn.implicitHeight + Math.round(compare.u * 1.1)
                width: ListView.view.width

                Rectangle {
                    anchors.fill: parent
                    color: Qt.rgba(1, 0.48, 0.1, 0.12)
                    radius: Math.round(compare.u * 0.4)
                    visible: songRow.current
                }
                Rectangle {
                    anchors.bottom: parent.bottom
                    color: Qt.rgba(1, 1, 1, 0.08)
                    height: 1
                    width: parent.width
                }
                Column {
                    id: songColumn

                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - Math.round(compare.u * 0.8)

                    Item {
                        height: songTexts.height
                        width: parent.width

                        Column {
                            id: songTexts

                            anchors.left: parent.left
                            anchors.right: playButton.left
                            anchors.rightMargin: Math.round(compare.u * 0.5)
                            opacity: songRow.modelData.url === "" ? 0.45 : 1

                    Text {
                        color: songRow.current ? compare.player.accent : compare.player.textMain
                        elide: Text.ElideRight
                        font.pixelSize: Math.round(compare.f * 0.95)
                        font.weight: Font.DemiBold
                        text: songRow.modelData.title
                        width: parent.width
                    }
                    Text {
                        color: compare.player.textDim
                        elide: Text.ElideRight
                        font.pixelSize: Math.round(compare.f * 0.78)
                        text: songRow.modelData.url === "" ? "not on this " + compare.player.deviceName().toLowerCase() : (songRow.modelData.artist || "")
                        visible: text !== ""
                        width: parent.width
                    }
                        }
                        // Play / pause (a tap on the title does the same).
                        Rectangle {
                            id: playButton

                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            color: songRow.current ? compare.player.accent : (playArea.pressed || playArea.containsMouse ? "#3a3a46" : "#2c2c36")
                            height: Math.round(compare.u * (compare.player.desktop ? 2.0 : 2.6))
                            radius: height / 2
                            visible: songRow.modelData.url !== ""
                            width: height

                            DJ.PlayerIcon {
                                anchors.centerIn: parent
                                color: songRow.current ? "#111111" : "#e0e0e6"
                                height: Math.round(parent.height * 0.45)
                                name: songRow.current && compare.player.playing ? "pause" : "play"
                                width: height
                            }
                        }
                        MouseArea {
                            id: playArea

                            anchors.fill: parent
                            enabled: songRow.modelData.url !== ""
                            hoverEnabled: compare.player.desktop
                            onClicked: compare.play(songRow.modelData)
                        }
                    }
                    Flow {
                        spacing: Math.round(compare.u * 0.4)
                        topPadding: Math.round(compare.u * 0.4)
                        width: parent.width

                        Repeater {
                            model: songRow.modelData.inside

                            Rectangle {
                                id: chip

                                required property string modelData
                                readonly property bool marked: !!compare.marks[modelData + "\n" + songRow.modelData.id]

                                border.color: marked ? "#ff6b6b" : "#44444f"
                                border.width: 1
                                color: marked ? "#5a1d24" : (chipArea.pressed || chipArea.containsMouse ? "#3a3a46" : "#2c2c36")
                                height: Math.round(compare.u * (compare.player.desktop ? 1.9 : 2.3))
                                radius: height / 2
                                width: Math.min(songColumn.width, chipText.implicitWidth + Math.round(compare.u * 1.7))

                                Text {
                                    id: chipText

                                    anchors.centerIn: parent
                                    color: chip.marked ? "#ffb3bb" : "#d4d4dc"
                                    elide: Text.ElideRight
                                    font.pixelSize: Math.round(compare.f * 0.8)
                                    font.strikeout: chip.marked
                                    text: compare.nameOf(chip.modelData)
                                    width: Math.min(implicitWidth, songColumn.width - Math.round(compare.u * 1.7))
                                }
                                MouseArea {
                                    id: chipArea

                                    anchors.fill: parent
                                    enabled: Mixxx.PcSync.playlistsEditable
                                    hoverEnabled: compare.player.desktop
                                    onClicked: compare.mark(chip.modelData, songRow.modelData.id)
                                }
                            }
                        }
                    }
                }
            }
        }

        Item {
            id: foot

            anchors.bottom: parent.bottom
            height: footButtons.height + (footText.visible ? footText.implicitHeight + Math.round(compare.u * 0.4) : 0)
            width: parent.width

            Text {
                id: footText

                color: compare.armed ? "#ffb3bb" : compare.player.textDim
                font.pixelSize: Math.round(compare.f * 0.78)
                text: compare.armed ? "Tap again: the songs leave these playlists. The files stay." : compare.message
                visible: compare.results && text !== ""
                width: parent.width
                wrapMode: Text.Wrap
            }
            Item {
                id: footButtons

                anchors.bottom: parent.bottom
                height: Math.round(compare.u * 2.4)
                width: parent.width

                Pill {
                    text: compare.results ? "Back" : "Cancel"
                    onClicked: {
                        if (!compare.back())
                            compare.close();
                    }
                }
                Row {
                    anchors.right: parent.right
                    spacing: Math.round(compare.u * 0.5)

                    Pill {
                        enabled: compare.chosen.length > 1
                        main: true
                        text: compare.chosen.length > 1 ? "Compare " + compare.chosen.length : "Compare"
                        visible: !compare.results
                        onClicked: compare.show()
                    }
                    Pill {
                        danger: true
                        text: (compare.armed ? "Really remove " : "Remove ") + compare.markCount
                        visible: compare.results && compare.markCount > 0
                        onClicked: compare.removeMarked()
                    }
                    Pill {
                        text: "Close"
                        visible: compare.results
                        onClicked: compare.close()
                    }
                }
            }
        }
    }
}
