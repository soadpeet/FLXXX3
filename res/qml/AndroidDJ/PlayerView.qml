import "../AdvSettings"
import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode (UTILITY > PLAYER MODE): a music player in the style of phone players like
// Poweramp, not in the look of the DJ screens. Library with tabs (tracks, playlists, artists,
// albums, folders) and search, a mini player at the bottom, and NOW PLAYING with a big cover,
// stars, comment and the waveform as seek bar. The track plays on deck 1.
// The lists come from the same library as in the DJ mode (lib.browse, the BROWSE screen):
// this view only drives it with its own look. Stars and comments are notes of FLXXX3
// (Mixxx.TrackNotes); music files and stick data stay as they are.
Rectangle {
    id: root

    // The main window (chooseSource, chosenSource) and the Library item.
    required property var host
    required property var lib
    readonly property var browse: lib ? lib.browse : null
    readonly property var tracklist: browse ? browse.tracklist : null

    readonly property bool wide: width > height
    // Phone and tablet: from the screen size. Computer: not larger than about 4 mm, the player
    // is made for a hand-held screen and would be huge in a full-screen window.
    readonly property real u: Qt.platform.os === "android" ? Math.max(8, Math.min(width, height) / 28) : Math.max(8, Math.min(Math.min(width, height) / 28, Screen.pixelDensity * 4.2))
    // Font unit: text a bit larger than the layout unit.
    readonly property real f: u * 1.2

    // ---- colours ----
    readonly property color bg: "#0d0d10"
    readonly property color card: "#1c1c22"
    readonly property color textMain: "#f2f2f5"
    readonly property color textDim: "#9a9aa3"
    readonly property var palette: ["#ff7a3d", "#f43f5e", "#a855f7", "#3b82f6", "#14b8a6", "#22c55e", "#eab308", "#ec4899"]
    function colorFor(info) {
        const text = info ? String(info.artist || "") + String(info.title || "") : "";
        let h = 0;
        for (let i = 0; i < text.length; ++i)
            h = (h * 31 + text.charCodeAt(i)) >>> 0;
        return root.palette[h % root.palette.length];
    }
    readonly property color accent: current ? colorFor(current) : root.palette[0]

    function timeText(seconds) {
        if (!(seconds > 0))
            return "0:00";
        const s = Math.round(seconds);
        return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0");
    }

    color: bg

    // Nothing below reacts to touches.
    MouseArea {
        acceptedButtons: Qt.AllButtons
        anchors.fill: parent
        preventStealing: true
        onWheel: wheel => wheel.accepted = true
    }

    // ================= library state =================
    // tracks, playlists, artists, albums, folders
    property string tab: "tracks"
    readonly property var tabs: [
        { id: "tracks", t: "Titel" }, { id: "playlists", t: "Playlists" }, { id: "artists", t: "Künstler" },
        { id: "albums", t: "Alben" }, { id: "folders", t: "Ordner" }]
    property bool searchOpen: false
    // A playlist, artist, album or folder is open: its name in the header (with a back arrow).
    property string detail: ""
    property int listRevision: 0

    readonly property bool showTracks: {
        if (root.searchOpen || root.tab === "tracks")
            return true;
        if (root.tab === "playlists")
            return root.detail !== "";
        if (!root.browse)
            return false;
        return root.browse.drillValue !== "";
    }
    readonly property var entries: {
        root.listRevision;
        if (!root.browse)
            return [];
        if (root.tab === "playlists")
            return root.browse.treeItems.filter(item => item.kind === "node");
        return root.browse.values || [];
    }
    function entryText(entry) {
        if (root.tab === "playlists")
            return entry.label;
        if (root.tab === "folders")
            return entry.tracksHere ? "Titel in diesem Ordner" : root.browse.folderName(entry.value);
        return String(entry.value);
    }
    function entryCount(entry) {
        return entry.count !== undefined ? entry.count + " Titel" : "";
    }

    // The source of the lists: the chosen one of the DJ mode, else the first stick, else the
    // own folders of the device.
    function ensureSource() {
        if (!root.host || root.host.chosenSource !== "")
            return;
        if (Mixxx.DeviceStatus.stick1Present)
            root.host.chooseSource("USB1", Mixxx.DeviceStatus.stickInfo(1).label || "USB1");
        else if (Mixxx.DeviceStatus.stick2Present)
            root.host.chooseSource("USB2", Mixxx.DeviceStatus.stickInfo(2).label || "USB2");
        else
            root.host.chooseSource("TABLET", root.deviceName());
    }
    // The own storage of the device: "Handy" on a phone, "Tablet" on a tablet, else the name
    // the system gives (PC on Windows).
    function deviceName() {
        const name = Mixxx.DeviceStatus.tabletInfo().name || "";
        if (name !== "" && name !== "TABLET")
            return name;
        const shortSideMm = Math.min(Screen.width, Screen.height) / Math.max(1, Screen.pixelDensity);
        return shortSideMm < 100 ? "Handy" : "Tablet";
    }
    function sourceName() {
        if (!root.host)
            return "";
        const kind = root.host.chosenSource;
        if (kind === "USB1" || kind === "USB2") {
            const info = Mixxx.DeviceStatus.stickInfo(kind === "USB1" ? 1 : 2);
            return info.label || kind;
        }
        return kind === "TABLET" ? root.deviceName() : "";
    }
    // All tracks of the source again (after a playlist was open).
    function showAllTracks() {
        if (root.lib.playlistOpen)
            root.host.chooseSource(root.host.chosenSource, root.lib.sourceTitle);
    }
    function selectTab(id) {
        if (!root.browse)
            return;
        root.ensureSource();
        root.searchOpen = false;
        root.detail = "";
        root.tab = id;
        if (id === "playlists") {
            root.showAllTracks();
            root.lib.mode = "PLAYLIST";
            root.browse.treeStack = [];
            root.browse.inMyLists = false;
            root.browse.treeBuild();
        } else {
            root.showAllTracks();
            root.lib.mode = "BROWSE";
            root.browse.selectCategory(id === "artists" ? "ARTIST" : id === "albums" ? "ALBUM" : id === "folders" ? "FOLDER" : "TRACK");
        }
        root.listRevision++;
        trackView.positionViewAtBeginning();
        entryView.positionViewAtBeginning();
    }
    function openEntry(entry) {
        if (root.tab === "playlists") {
            const depth = root.browse.treeStack.length;
            root.browse.treeTap(entry);
            // A folder of playlists opens one level deeper, a playlist shows its tracks.
            if (root.browse.treeStack.length === depth)
                root.detail = entry.label;
        } else if (root.tab === "folders") {
            if (entry.tracksHere || !root.browse.folderHasChildren(entry.value))
                root.browse.showFolderTracks(entry.value);
            else
                root.browse.openFolder(entry.value);
            root.detail = root.browse.folderName(entry.value);
        } else {
            root.browse.drill(String(entry.value));
            root.detail = String(entry.value);
        }
        root.listRevision++;
        trackView.positionViewAtBeginning();
        entryView.positionViewAtBeginning();
    }
    readonly property bool canGoBack: root.searchOpen || root.detail !== "" || (root.tab === "playlists" && root.browse && root.browse.treeStack.length > 0)
        || (root.tab === "folders" && root.browse && root.browse.folderPath !== root.browse.folderRoot)
    function goBack() {
        if (root.searchOpen) {
            root.closeSearch();
            return;
        }
        if (root.tab === "playlists") {
            if (root.detail !== "")
                root.detail = "";
            else
                root.browse.treeBack();
        } else if (root.tab === "folders") {
            root.browse.back();
            root.detail = root.browse.drillValue !== "" ? root.browse.folderName(root.browse.folderPath) : "";
        } else {
            root.browse.back();
            root.detail = "";
        }
        root.listRevision++;
    }
    // The Android BACK key (from the main window): one step back, at the top the question
    // whether to close the app.
    function backPressed() {
        if (folderDialog.opened || quitDialog.opened || sourceMenu.opened || moreMenu.opened || syncDialog.opened) {
            syncDialog.close();
            folderDialog.close();
            quitDialog.close();
            sourceMenu.close();
            moreMenu.close();
        } else if (root.nowPlayingOpen) {
            root.nowPlayingOpen = false;
        } else if (root.canGoBack) {
            root.goBack();
        } else {
            quitDialog.open();
        }
    }
    function openSearch() {
        root.ensureSource();
        root.showAllTracks();
        root.searchOpen = true;
        root.lib.mode = "SEARCH";
        searchField.text = "";
        searchField.forceActiveFocus();
    }
    function closeSearch() {
        root.searchOpen = false;
        searchField.focus = false;
        root.selectTab(root.tab);
    }
    function headerTitle() {
        if (root.searchOpen)
            return "Suche";
        if (root.detail !== "")
            return root.detail;
        if (root.tab === "playlists" && root.browse && root.browse.treeStack.length > 0)
            return root.browse.treeStack[root.browse.treeStack.length - 1].label;
        return "Bibliothek";
    }

    onVisibleChanged: {
        if (visible)
            Qt.callLater(() => root.selectTab(root.tab));
    }
    Connections {
        function onLayoutChanged() { root.listRevision++; }
        function onModelReset() { root.listRevision++; }

        target: root.tracklist
        ignoreUnknownSignals: true
    }
    Connections {
        function onValuesChanged() { root.listRevision++; }
        function onTreeItemsChanged() { root.listRevision++; }

        target: root.browse
        ignoreUnknownSignals: true
    }

    // ================= playback =================
    readonly property var deck: Mixxx.PlayerManager.getPlayer("[Channel1]")
    Mixxx.ControlProxy { id: playProxy; group: "[Channel1]"; key: "play" }
    Mixxx.ControlProxy { id: durationProxy; group: "[Channel1]"; key: "duration" }
    Mixxx.ControlProxy { id: bpmProxy; group: "[Channel1]"; key: "file_bpm" }
    Mixxx.ControlProxy {
        id: positionProxy

        group: "[Channel1]"
        key: "playposition"

        onValueChanged: {
            // End of the track: the next one (or the same again with REPEAT).
            if (value >= 0.998 && root.current && !root.endHandled) {
                root.endHandled = true;
                Qt.callLater(() => root.repeat ? root.playIndex(root.queueIndex) : root.next(true));
            } else if (value < 0.99) {
                root.endHandled = false;
            }
        }
    }
    readonly property bool playing: playProxy.value > 0
    property bool endHandled: false
    property bool shuffle: false
    property bool repeat: false
    // The list a track was started from: [{ url, info, row }]; NEXT / PREVIOUS go through it.
    property var queue: []
    property int queueIndex: -1
    readonly property var current: queueIndex >= 0 && queueIndex < queue.length ? queue[queueIndex].info : null
    property bool nowPlayingOpen: false

    function playRow(row) {
        if (!root.tracklist)
            return;
        // The song screen opens at once and the track loads first; the queue of the
        // whole list is built right after (it takes a moment with long lists).
        const firstInfo = root.tracklist.rowInfo(row);
        firstInfo.url = String(root.tracklist.getUrl(row));
        root.queue = [{ url: firstInfo.url, info: firstInfo, row: row }];
        root.nowPlayingOpen = true;
        root.playIndex(0);
        Qt.callLater(root.buildQueue, row, firstInfo.url);
    }
    function buildQueue(row, url) {
        // The user may have picked another song meanwhile.
        if (!root.tracklist || root.queue.length !== 1 || root.queue[0].url !== url)
            return;
        const n = Math.min(root.tracklist.rowCount(), 3000);
        const list = [];
        let start = 0;
        for (let r = 0; r < n; ++r) {
            const info = root.tracklist.rowInfo(r);
            info.url = String(root.tracklist.getUrl(r));
            list.push({ url: info.url, info: info, row: r });
            if (r === row)
                start = list.length - 1;
        }
        if (list.length === 0 || list[start].url !== url)
            return;
        root.queue = list;
        root.queueIndex = start;
    }
    function playIndex(i) {
        if (i < 0 || i >= root.queue.length)
            return;
        const entry = root.queue[i];
        // Rekordbox data (waveform, beat grid, cues) is read when the model gives the track.
        if (root.tracklist && entry.row < root.tracklist.rowCount() && String(root.tracklist.getUrl(entry.row)) === entry.url && root.tracklist.getTrack)
            root.tracklist.getTrack(entry.row);
        root.queueIndex = i;
        root.endHandled = false;
        playProxy.value = 0;
        root.deck.loadTrackFromLocationUrl(entry.url, true);
    }
    function next(automatic) {
        if (root.queue.length === 0)
            return;
        if (root.shuffle && root.queue.length > 1) {
            let i = root.queueIndex;
            while (i === root.queueIndex)
                i = Math.floor(Math.random() * root.queue.length);
            root.playIndex(i);
        } else if (root.queueIndex + 1 < root.queue.length) {
            root.playIndex(root.queueIndex + 1);
        } else if (automatic) {
            playProxy.value = 0;
        }
    }
    function previous() {
        // Like other players: more than 3 s in, back to the start of the track.
        if (positionProxy.value * durationProxy.value > 3) {
            positionProxy.value = 0;
            return;
        }
        if (root.queueIndex > 0)
            root.playIndex(root.queueIndex - 1);
        else
            positionProxy.value = 0;
    }
    function togglePlay() {
        if (root.current)
            playProxy.value = root.playing ? 0 : 1;
    }

    // ---- stars and comment of the current track ----
    readonly property var note: Mixxx.TrackNotes.revision >= 0 && current ? Mixxx.TrackNotes.note(current.url) : ({})
    readonly property bool hasNote: !!note && note.rating !== undefined
    readonly property int rating: hasNote ? note.rating : (current ? current.rating || 0 : 0)
    readonly property string comment: hasNote ? note.comment : (current ? current.comment || "" : "")
    function setRating(stars) {
        if (root.current)
            Mixxx.TrackNotes.setNote(root.current, stars === root.rating ? 0 : stars, root.comment);
    }
    // Sliding over the stars: sets exactly this number (0 at the left edge).
    function setRatingTo(stars) {
        if (root.current && stars !== root.rating)
            Mixxx.TrackNotes.setNote(root.current, stars, root.comment);
    }
    function setComment(text) {
        if (root.current)
            Mixxx.TrackNotes.setNote(root.current, root.rating, text);
    }
    function ratingOf(info) {
        const n = Mixxx.TrackNotes.revision >= 0 ? Mixxx.TrackNotes.note(info.url) : ({});
        return n && n.rating !== undefined ? n.rating : (info.rating || 0);
    }

    // ================= library screen =================
    Item {
        id: header

        height: Math.round(root.u * 3.4)

        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
        }

        DJ.PlayerIcon {
            id: backIcon

            color: root.textMain
            height: Math.round(root.u * 1.5)
            name: "back"
            visible: root.canGoBack
            width: height

            anchors {
                left: parent.left
                leftMargin: Math.round(root.u * 0.8)
                verticalCenter: parent.verticalCenter
            }
            TapHandler {
                margin: root.u
                onTapped: root.goBack()
            }
        }
        Text {
            color: root.textMain
            elide: Text.ElideRight
            font.pixelSize: Math.round(root.f * 1.35)
            font.weight: Font.DemiBold
            text: root.headerTitle()
            visible: !root.searchOpen

            anchors {
                left: root.canGoBack ? backIcon.right : parent.left
                leftMargin: Math.round(root.u * 0.8)
                right: headerIcons.left
                rightMargin: root.u
                verticalCenter: parent.verticalCenter
            }
        }
        // Search field (in place of the title).
        Rectangle {
            color: root.card
            height: Math.round(root.u * 2.3)
            radius: height / 2
            visible: root.searchOpen

            anchors {
                left: backIcon.right
                leftMargin: Math.round(root.u * 0.8)
                right: headerIcons.left
                rightMargin: root.u
                verticalCenter: parent.verticalCenter
            }

            TextField {
                id: searchField

                anchors.fill: parent
                anchors.leftMargin: root.u
                anchors.rightMargin: root.u
                background: null
                color: root.textMain
                font.pixelSize: Math.round(root.f * 1.0)
                inputMethodHints: Qt.ImhNoPredictiveText
                placeholderText: "Titel, Künstler, Album"
                placeholderTextColor: root.textDim
                verticalAlignment: TextInput.AlignVCenter

                onTextChanged: {
                    if (!root.searchOpen || !root.browse)
                        return;
                    root.browse.input = text;
                    searchDebounce.restart();
                }
            }
            Timer {
                id: searchDebounce

                interval: 300
                onTriggered: {
                    if (root.browse)
                        root.browse.applySearch();
                    root.listRevision++;
                }
            }
        }
        Row {
            id: headerIcons

            spacing: Math.round(root.u * 1.2)

            anchors {
                right: parent.right
                rightMargin: Math.round(root.u * 0.8)
                verticalCenter: parent.verticalCenter
            }

            DJ.PlayerIcon {
                color: root.textMain
                height: Math.round(root.u * 1.5)
                name: root.searchOpen ? "close" : "search"
                width: height

                TapHandler {
                    margin: root.u * 0.5
                    onTapped: root.searchOpen ? root.closeSearch() : root.openSearch()
                }
            }
            DJ.PlayerIcon {
                color: root.textMain
                height: Math.round(root.u * 1.5)
                name: "more"
                width: height

                TapHandler {
                    margin: root.u * 0.5
                    onTapped: moreMenu.open()
                }
            }
        }
    }
    // ---- tabs (chips) ----
    ListView {
        id: tabRow

        clip: true
        height: Math.round(root.u * 2.3)
        model: root.tabs
        orientation: ListView.Horizontal
        spacing: Math.round(root.u * 0.45)
        visible: !root.searchOpen

        anchors {
            left: parent.left
            leftMargin: Math.round(root.u * 0.8)
            right: parent.right
            top: header.bottom
        }

        delegate: Rectangle {
            required property var modelData
            readonly property bool active: root.tab === modelData.id

            color: active ? root.accent : root.card
            height: tabRow.height
            radius: height / 2
            width: tabText.implicitWidth + Math.round(root.u * 1.8)

            Text {
                id: tabText

                anchors.centerIn: parent
                color: parent.active ? "#111111" : "#c9c9d1"
                font.pixelSize: Math.round(root.f * 0.85)
                font.weight: parent.active ? Font.DemiBold : Font.Normal
                text: parent.modelData.t
            }
            TapHandler {
                onTapped: root.selectTab(parent.modelData.id)
            }
        }
    }
    // Source line: which stick / the device, a tap chooses another one.
    Row {
        id: sourceLine

        spacing: Math.round(root.u * 0.4)

        anchors {
            left: parent.left
            leftMargin: Math.round(root.u * 1.0)
            top: root.searchOpen ? header.bottom : tabRow.bottom
            topMargin: Math.round(root.u * 0.6)
        }

        DJ.PlayerIcon {
            anchors.verticalCenter: parent.verticalCenter
            color: root.textDim
            height: Math.round(root.u * 0.95)
            name: "source"
            width: height
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            color: root.textDim
            font.pixelSize: Math.round(root.f * 0.8)
            text: (root.sourceName() || "Keine Quelle") + "  ·  " + (root.showTracks ? (root.listRevision >= 0 && root.tracklist ? root.tracklist.rowCount() : 0) + " Titel" : root.entries.length + " Einträge")
        }
        TapHandler {
            onTapped: sourceMenu.open()
        }
    }

    // Connection with the other FLXXX3 (WLAN SYNC): on the computer the phones that are
    // connected now, on the phone the computer. A tap opens the sync dialog.
    Item {
        id: syncChip

        readonly property var sync: Mixxx.PcSync
        readonly property bool server: sync.serverAvailable
        readonly property bool online: server ? sync.connectedDevices.length > 0 : sync.pcOnline

        height: chipRow.height
        visible: server ? sync.serverEnabled : sync.paired
        width: chipRow.width

        anchors {
            right: parent.right
            rightMargin: Math.round(root.u * 1.0)
            verticalCenter: sourceLine.verticalCenter
        }

        Row {
            id: chipRow

            spacing: Math.round(root.u * 0.4)

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            color: syncChip.online ? "#33d17a" : "#6a6a73"
            height: Math.round(root.u * 0.55)
            radius: height / 2
            width: height
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            color: syncChip.online ? root.textMain : root.textDim
            font.pixelSize: Math.round(root.f * 0.8)
            text: syncChip.server ? (syncChip.online ? syncChip.sync.connectedDevices.join(", ").replace(/^FLXXX3 /, "") + " verbunden" : "Kein Handy verbunden") : (syncChip.sync.pcName || "PC") + (syncChip.online ? " verbunden" : " nicht erreichbar")
        }
        }
        MouseArea {
            anchors.fill: parent
            anchors.margins: -Math.round(root.u / 2)
            onClicked: syncDialog.open()
        }
    }

    // ---- list of entries (playlists, artists, albums, folders) ----
    ListView {
        id: entryView

        bottomMargin: miniPlayer.visible ? miniPlayer.height + root.u : root.u
        clip: true
        model: root.entries
        visible: !root.showTracks

        anchors {
            bottom: parent.bottom
            left: parent.left
            right: parent.right
            top: sourceLine.bottom
            topMargin: Math.round(root.u * 0.5)
        }

        delegate: Item {
            required property var modelData

            height: Math.round(root.u * 3.4)
            width: ListView.view.width

            Rectangle {
                id: entryIcon

                color: root.colorFor({ artist: parent.modelData.label || parent.modelData.value, title: "" })
                height: Math.round(root.u * 2.4)
                opacity: 0.85
                radius: root.tab === "artists" ? height / 2 : Math.round(root.u * 0.35)
                width: height

                anchors {
                    left: parent.left
                    leftMargin: Math.round(root.u * 1.0)
                    verticalCenter: parent.verticalCenter
                }

                Text {
                    anchors.centerIn: parent
                    color: "#111111"
                    font.pixelSize: Math.round(root.f * 1.0)
                    font.weight: Font.DemiBold
                    text: String(root.entryText(parent.parent.modelData)).trim().charAt(0).toUpperCase()
                }
            }
            Column {
                anchors {
                    left: entryIcon.right
                    leftMargin: Math.round(root.u * 0.8)
                    right: parent.right
                    rightMargin: root.u
                    verticalCenter: parent.verticalCenter
                }

                Text {
                    color: root.textMain
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.f * 0.95)
                    text: root.entryText(parent.parent.modelData)
                    width: parent.width
                }
                Text {
                    color: root.textDim
                    font.pixelSize: Math.round(root.f * 0.75)
                    text: root.entryCount(parent.parent.modelData)
                    visible: text !== ""
                }
            }
            TapHandler {
                onTapped: root.openEntry(parent.modelData)
            }
        }
    }

    // ---- list of tracks ----
    ListView {
        id: trackView

        bottomMargin: miniPlayer.visible ? miniPlayer.height + root.u : root.u
        cacheBuffer: Math.round(root.u * 20)
        clip: true
        model: root.showTracks ? root.tracklist : null
        visible: root.showTracks

        anchors {
            bottom: parent.bottom
            left: parent.left
            right: parent.right
            top: sourceLine.bottom
            topMargin: Math.round(root.u * 0.5)
        }

        delegate: Rectangle {
            id: trackRow

            required property int index
            required property var cover_art
            readonly property var info: root.listRevision >= 0 && root.tracklist ? root.tracklist.rowInfo(index) : ({})
            readonly property bool isCurrent: root.current && root.tracklist && String(root.tracklist.getUrl(index)) === root.current.url

            color: rowTap.pressed ? "#24242c" : (isCurrent ? "#1a1420" : "transparent")
            height: Math.round(root.u * 3.4)
            width: ListView.view.width

            Rectangle {
                id: cover

                clip: true
                color: root.colorFor(trackRow.info)
                height: Math.round(root.u * 2.5)
                radius: Math.round(root.u * 0.35)
                width: height

                anchors {
                    left: parent.left
                    leftMargin: Math.round(root.u * 1.0)
                    verticalCenter: parent.verticalCenter
                }

                Image {
                    anchors.fill: parent
                    asynchronous: true
                    fillMode: Image.PreserveAspectCrop
                    source: trackRow.cover_art || ""
                    sourceSize: Qt.size(128, 128)
                }
            }
            Column {
                spacing: Math.round(root.u * 0.1)

                anchors {
                    left: cover.right
                    leftMargin: Math.round(root.u * 0.8)
                    right: stars.left
                    rightMargin: Math.round(root.u * 0.6)
                    verticalCenter: parent.verticalCenter
                }

                Text {
                    color: trackRow.isCurrent ? root.accent : root.textMain
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.f * 0.95)
                    font.weight: Font.DemiBold
                    text: trackRow.info.title || ""
                    width: parent.width
                }
                Text {
                    color: root.textDim
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.f * 0.78)
                    text: (trackRow.info.artist || "") + (trackRow.info.duration > 0 ? "  ·  " + root.timeText(trackRow.info.duration) : "")
                    width: parent.width
                }
            }
            Text {
                id: stars

                readonly property int n: Mixxx.TrackNotes.revision >= 0 && trackRow.info.url ? root.ratingOf(trackRow.info) : 0

                color: "#f5b942"
                font.pixelSize: Math.round(root.f * 0.7)
                text: n > 0 ? "★".repeat(n) : ""

                anchors {
                    right: parent.right
                    rightMargin: Math.round(root.u * 1.0)
                    verticalCenter: parent.verticalCenter
                }
            }
            TapHandler {
                id: rowTap

                onTapped: root.playRow(trackRow.index)
            }
        }

        // Empty list: a hint, on the device without music folders the button to add one.
        Column {
            anchors.centerIn: parent
            spacing: Math.round(root.u * 0.8)
            visible: root.listRevision >= 0 && root.tracklist && root.tracklist.rowCount() === 0

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.9)
                text: root.searchOpen ? "Nichts gefunden" : (Mixxx.Library.libraryScanActive ? "Musik wird eingelesen …" : "Keine Titel")
            }
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                color: addFolderTap.pressed ? Qt.darker(root.accent, 1.2) : root.accent
                height: Math.round(root.u * 2.4)
                radius: height / 2
                visible: !root.searchOpen && root.host && root.host.chosenSource === "TABLET"
                width: addFolderText.implicitWidth + Math.round(root.u * 2)

                Text {
                    id: addFolderText

                    anchors.centerIn: parent
                    color: "#111111"
                    font.pixelSize: Math.round(root.f * 0.9)
                    font.weight: Font.DemiBold
                    text: "Musikordner hinzufügen"
                }
                TapHandler {
                    id: addFolderTap

                    onTapped: folderDialog.openList()
                }
            }
        }
    }

    // ================= reading music folders: progress =================
    // The scanner does not know the total in advance: a running bar, the number of new
    // tracks read so far and the current file.
    Rectangle {
        id: scanCard

        property int count: 0
        property string file: ""

        color: "#26262e"
        height: Math.round(root.u * 4.2)
        radius: Math.round(root.u * 0.7)
        visible: Mixxx.Library.libraryScanActive && !root.nowPlayingOpen
        z: 5

        anchors {
            bottom: miniPlayer.visible ? miniPlayer.top : parent.bottom
            bottomMargin: Math.round(root.u * 0.6)
            left: parent.left
            leftMargin: Math.round(root.u * 0.5)
            right: parent.right
            rightMargin: Math.round(root.u * 0.5)
        }

        Connections {
            function onProgress(path) {
                scanCard.count++;
                scanCard.file = path.substring(path.lastIndexOf("/") + 1);
            }
            function onStarted() {
                scanCard.count = 0;
                scanCard.file = "";
            }

            target: Mixxx.Library.scanner
        }
        Connections {
            function onLibraryScanActiveChanged() {
                if (Mixxx.Library.libraryScanActive) {
                    scanCard.count = 0;
                    scanCard.file = "";
                }
            }

            target: Mixxx.Library
        }
        // Taps on the card stay here.
        MouseArea {
            anchors.fill: parent
        }
        Column {
            spacing: Math.round(root.u * 0.15)

            anchors {
                left: parent.left
                leftMargin: Math.round(root.u * 0.9)
                right: cancelScan.left
                rightMargin: Math.round(root.u * 0.6)
                verticalCenter: parent.verticalCenter
                verticalCenterOffset: -Math.round(root.u * 0.25)
            }
            Text {
                color: root.textMain
                font.pixelSize: Math.round(root.f * 0.9)
                font.weight: Font.DemiBold
                text: "Musik wird eingelesen …" + (scanCard.count > 0 ? "  " + scanCard.count + " neue Titel" : "")
            }
            Text {
                color: root.textDim
                elide: Text.ElideMiddle
                font.pixelSize: Math.round(root.f * 0.75)
                text: scanCard.file !== "" ? scanCard.file : "Ordner werden durchsucht"
                width: parent.width
            }
        }
        Text {
            id: cancelScan

            color: cancelArea.pressed ? root.textMain : root.textDim
            font.pixelSize: Math.round(root.f * 0.85)
            text: Mixxx.Library.scanner.cancelling ? "Bricht ab …" : "Abbrechen"

            anchors {
                right: parent.right
                rightMargin: Math.round(root.u * 0.9)
                verticalCenter: parent.verticalCenter
                verticalCenterOffset: -Math.round(root.u * 0.25)
            }
            MouseArea {
                id: cancelArea

                anchors.fill: parent
                anchors.margins: -Math.round(root.u * 0.5)
                onClicked: Mixxx.Library.scanner.cancel()
            }
        }
        // Running bar at the bottom edge of the card.
        Item {
            clip: true
            height: Math.max(3, Math.round(root.u * 0.22))

            anchors {
                bottom: parent.bottom
                bottomMargin: Math.round(root.u * 0.55)
                left: parent.left
                leftMargin: Math.round(root.u * 0.9)
                right: parent.right
                rightMargin: Math.round(root.u * 0.9)
            }
            Rectangle {
                anchors.fill: parent
                color: "#3a3a44"
                radius: height / 2
            }
            Rectangle {
                id: scanBar

                color: root.accent
                height: parent.height
                radius: height / 2
                width: parent.width * 0.3

                NumberAnimation on x {
                    duration: 1300
                    from: -scanBar.width
                    loops: Animation.Infinite
                    running: scanCard.visible
                    to: scanBar.parent.width
                }
            }
        }
    }

    // ================= mini player =================
    Rectangle {
        id: miniPlayer

        clip: true
        color: "#202028"
        height: Math.round(root.u * 4.0)
        radius: Math.round(root.u * 0.7)
        visible: root.current !== null && !root.nowPlayingOpen

        anchors {
            bottom: parent.bottom
            bottomMargin: Math.round(root.u * 0.6)
            left: parent.left
            leftMargin: Math.round(root.u * 0.5)
            right: parent.right
            rightMargin: Math.round(root.u * 0.5)
        }

        // progress
        Rectangle {
            color: "#2e2e38"
            height: Math.max(2, Math.round(root.u * 0.12))
            width: parent.width

            Rectangle {
                color: root.accent
                height: parent.height
                width: parent.width * Math.max(0, Math.min(1, positionProxy.value))
            }
        }
        Rectangle {
            id: miniCover

            clip: true
            color: root.accent
            height: Math.round(root.u * 2.6)
            radius: Math.round(root.u * 0.35)
            width: height

            anchors {
                left: parent.left
                leftMargin: Math.round(root.u * 0.6)
                verticalCenter: parent.verticalCenter
            }

            Image {
                anchors.fill: parent
                asynchronous: true
                fillMode: Image.PreserveAspectCrop
                source: root.current ? root.current.cover || "" : ""
                sourceSize: Qt.size(128, 128)
            }
        }
        Column {
            anchors {
                left: miniCover.right
                leftMargin: Math.round(root.u * 0.7)
                right: miniButtons.left
                rightMargin: Math.round(root.u * 0.6)
                verticalCenter: parent.verticalCenter
            }

            Text {
                color: root.textMain
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.92)
                font.weight: Font.DemiBold
                text: root.current ? root.current.title || "" : ""
                width: parent.width
            }
            Text {
                color: root.textDim
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.78)
                text: root.current ? root.current.artist || "" : ""
                width: parent.width
            }
        }
        TapHandler {
            onTapped: root.nowPlayingOpen = true
        }
        Row {
            id: miniButtons

            spacing: Math.round(root.u * 1.0)

            anchors {
                right: parent.right
                rightMargin: Math.round(root.u * 0.9)
                verticalCenter: parent.verticalCenter
            }

            DJ.PlayerIcon {
                color: root.textMain
                height: Math.round(root.u * 1.6)
                name: root.playing ? "pause" : "play"
                width: height

                TapHandler {
                    margin: root.u * 0.5
                    onTapped: root.togglePlay()
                }
            }
            DJ.PlayerIcon {
                color: root.textMain
                height: Math.round(root.u * 1.4)
                name: "next"
                width: height

                TapHandler {
                    margin: root.u * 0.5
                    onTapped: root.next(false)
                }
            }
        }
    }

    // ================= NOW PLAYING =================
    DJ.PlayerNowPlaying {
        id: nowPlaying

        height: parent.height
        player: root
        width: parent.width
        y: root.nowPlayingOpen ? nowPlaying.dragOffset : parent.height
        visible: y < parent.height

        Behavior on y {
            enabled: !nowPlaying.dragging

            NumberAnimation {
                duration: 220
                easing.type: Easing.OutCubic
            }
        }
    }

    // ================= menus =================
    Popup {
        id: moreMenu

        modal: true
        parent: Overlay.overlay
        padding: Math.round(root.u * 0.4)
        width: Math.round(root.u * 12)
        x: parent ? parent.width - width - root.u : 0
        y: Math.round(root.u * 3)

        background: Rectangle {
            color: "#26262e"
            radius: Math.round(root.u * 0.6)

            // Taps on free space of the popup stay in it (never reach the list below).
            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }

        contentItem: Column {
            Repeater {
                model: [{ t: "Quelle wählen", a: "source" }, { t: Mixxx.PcSync.serverAvailable ? "Handy verbinden" : (Mixxx.PcSync.paired ? "PC-Sync" : "Mit PC verbinden"), a: "sync" }, { t: "Musikordner", a: "folders" }, { t: Mixxx.Library.libraryScanActive ? "Wird eingelesen …" : "Neu einlesen", a: "rescan" }, { t: "DJ-Modus", a: "dj" }, { t: "Beenden", a: "quit" }]

                Rectangle {
                    required property var modelData

                    color: menuTap.pressed ? "#33333d" : "transparent"
                    height: Math.round(root.u * 2.6)
                    radius: Math.round(root.u * 0.4)
                    width: moreMenu.availableWidth

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: root.u
                        anchors.verticalCenter: parent.verticalCenter
                        color: root.textMain
                        font.pixelSize: Math.round(root.f * 0.95)
                        text: parent.modelData.t
                    }
                    TapHandler {
                        id: menuTap

                        onTapped: {
                            moreMenu.close();
                            const a = parent.modelData.a;
                            if (a === "dj")
                                AdvSettings.playerMode = false;
                            else if (a === "sync")
                                syncDialog.open();
                            else if (a === "folders")
                                folderDialog.openList();
                            else if (a === "rescan") {
                                // New, changed and moved files of the music folders; the
                                // list refreshes when the scan ends (Connections below).
                                if (!Mixxx.Library.libraryScanActive)
                                    Mixxx.Library.rescanLibrary();
                            }
                            else if (a === "quit")
                                quitDialog.open();
                            else
                                sourceMenu.open();
                        }
                    }
                }
            }
        }
    }
    Popup {
        id: sourceMenu

        readonly property var sources: {
            const list = [];
            if (Mixxx.DeviceStatus.stick1Present)
                list.push({ kind: "USB1", t: Mixxx.DeviceStatus.stickInfo(1).label || "USB1" });
            if (Mixxx.DeviceStatus.stick2Present)
                list.push({ kind: "USB2", t: Mixxx.DeviceStatus.stickInfo(2).label || "USB2" });
            list.push({ kind: "TABLET", t: root.deviceName() });
            return list;
        }

        modal: true
        parent: Overlay.overlay
        padding: Math.round(root.u * 0.4)
        width: Math.round(root.u * 14)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round(parent.height * 0.25) : 0

        background: Rectangle {
            color: "#26262e"
            radius: Math.round(root.u * 0.6)

            // Taps on free space of the popup stay in it (never reach the list below).
            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }

        contentItem: Column {
            Text {
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.8)
                leftPadding: root.u
                text: "Quelle"
                topPadding: Math.round(root.u * 0.4)
                bottomPadding: Math.round(root.u * 0.4)
            }
            Repeater {
                model: sourceMenu.sources

                Rectangle {
                    required property var modelData
                    readonly property bool chosen: root.host && root.host.chosenSource === modelData.kind

                    color: sourceTap.pressed ? "#33333d" : "transparent"
                    height: Math.round(root.u * 2.6)
                    radius: Math.round(root.u * 0.4)
                    width: sourceMenu.availableWidth

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: root.u
                        anchors.verticalCenter: parent.verticalCenter
                        color: parent.chosen ? root.accent : root.textMain
                        font.pixelSize: Math.round(root.f * 0.95)
                        font.weight: parent.chosen ? Font.DemiBold : Font.Normal
                        text: parent.modelData.t
                    }
                    TapHandler {
                        id: sourceTap

                        onTapped: {
                            sourceMenu.close();
                            root.host.chooseSource(parent.modelData.kind, parent.modelData.t);
                            Qt.callLater(() => root.selectTab(root.tab));
                        }
                    }
                }
            }
        }
    }

    // ---- WLAN SYNC with FLXXX3 on the computer ----
    DJ.PlayerSyncDialog {
        id: syncDialog

        player: root
    }

    // ---- the question before the app closes (BACK at the top, menu > Beenden) ----
    Popup {
        id: quitDialog

        modal: true
        padding: Math.round(root.u * 1.2)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 22)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

            // Taps on free space of the popup stay in it (never reach the list below).
            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }
        Overlay.modal: Rectangle {
            color: "#b0000000"
        }

        contentItem: Column {
            spacing: Math.round(root.u * 0.6)

            Text {
                color: root.textMain
                font.pixelSize: Math.round(root.f * 1.15)
                font.weight: Font.DemiBold
                text: "FLXXX3 beenden?"
            }
            Text {
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.9)
                text: "Die Wiedergabe stoppt."
                width: parent.width
                wrapMode: Text.Wrap
            }
            Item {
                height: Math.round(root.u * 0.4)
                width: 1
            }
            Row {
                anchors.right: parent.right
                spacing: Math.round(root.u * 0.5)

                Repeater {
                    model: [{ t: "Abbrechen", a: "cancel" }, { t: "Beenden", a: "quit" }]

                    Rectangle {
                        required property var modelData
                        readonly property bool main: modelData.a === "quit"

                        color: main ? (quitTap.pressed ? Qt.darker(root.accent, 1.2) : root.accent) : (quitTap.pressed ? "#33333d" : "transparent")
                        height: Math.round(root.u * 2.4)
                        radius: height / 2
                        width: quitText.implicitWidth + Math.round(root.u * 2)

                        Text {
                            id: quitText

                            anchors.centerIn: parent
                            color: parent.main ? "#111111" : "#e0e0e6"
                            font.pixelSize: Math.round(root.f * 0.9)
                            font.weight: parent.main ? Font.DemiBold : Font.Normal
                            text: parent.modelData.t
                        }
                        TapHandler {
                            id: quitTap

                            onTapped: {
                                quitDialog.close();
                                if (parent.modelData.a === "quit")
                                    Mixxx.DeviceStatus.quitApp();
                            }
                        }
                    }
                }
            }
        }
    }

    // ---- music folders of the device: list, remove, add (folder browser) ----
    Popup {
        id: folderDialog

        // "list" or "browse"
        property string page: "list"
        property var folders: []
        property string path: ""
        property var subFolders: []
        property string message: ""
        property string removeAsk: ""
        readonly property var ownStorage: Mixxx.DeviceStatus.tabletInfo()

        function openList() {
            folderDialog.page = "list";
            folderDialog.removeAsk = "";
            folderDialog.folders = Mixxx.Library.libraryDirectories();
            folderDialog.open();
        }
        function browse(path) {
            folderDialog.page = "browse";
            folderDialog.message = "";
            folderDialog.path = path;
            folderDialog.subFolders = Mixxx.DeviceStatus.subDirectories(path);
        }
        function up() {
            const cut = folderDialog.path.lastIndexOf("/");
            if (cut <= 0 || folderDialog.path === folderDialog.ownStorage.path)
                return;
            folderDialog.browse(folderDialog.path.substring(0, cut));
        }
        function addHere() {
            // 0 = added, 1 = already in the library
            const result = Mixxx.Library.addSource(
                    (folderDialog.path.startsWith("/") ? "file://" : "file:///") + folderDialog.path);
            if (result === 0) {
                Mixxx.Library.rescanLibrary();
                folderDialog.openList();
                root.libraryChanged();
            } else if (result === 1) {
                folderDialog.message = "Dieser Ordner ist schon dabei.";
            } else {
                folderDialog.message = "Dieser Ordner kann nicht hinzugefügt werden.";
            }
        }

        modal: true
        padding: Math.round(root.u * 1.0)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 30)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round(parent.height * 0.12) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

            // Taps on free space of the popup stay in it (never reach the list below).
            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }
        Overlay.modal: Rectangle {
            color: "#b0000000"
        }

        contentItem: Column {
            spacing: Math.round(root.u * 0.6)

            // title line (browse: UP and the folder name)
            Row {
                spacing: Math.round(root.u * 0.5)
                width: parent.width

                DJ.PlayerIcon {
                    anchors.verticalCenter: parent.verticalCenter
                    color: root.textMain
                    height: Math.round(root.u * 1.3)
                    name: "back"
                    visible: folderDialog.page === "browse"
                    width: height

                    TapHandler {
                        margin: root.u * 0.5
                        onTapped: {
                            if (folderDialog.path === folderDialog.ownStorage.path)
                                folderDialog.openList();
                            else
                                folderDialog.up();
                        }
                    }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    color: root.textMain
                    elide: Text.ElideLeft
                    font.pixelSize: Math.round(root.f * 1.1)
                    font.weight: Font.DemiBold
                    text: folderDialog.page === "list" ? "Musikordner" : (folderDialog.path === folderDialog.ownStorage.path ? root.deviceName() : folderDialog.path.substring(folderDialog.path.lastIndexOf("/") + 1))
                    width: parent.width - Math.round(root.u * 2)
                }
            }
            Text {
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.8)
                text: folderDialog.page === "list"
                      ? (folderDialog.folders.length === 0 ? "Noch kein Ordner. Füge den Ordner mit deiner Musik hinzu." : "Diese Ordner liest FLXXX3 als Quelle " + root.deviceName() + ".")
                      : "Tippe auf einen Ordner, um hineinzugehen."
                width: parent.width
                wrapMode: Text.Wrap
            }
            ListView {
                clip: true
                height: Math.min(contentHeight, Math.round(root.u * 16))
                model: folderDialog.page === "list" ? folderDialog.folders : folderDialog.subFolders
                width: parent.width

                delegate: Rectangle {
                    required property var modelData
                    readonly property string text: folderDialog.page === "list" ? String(modelData.path || modelData) : String(modelData)

                    color: folderRowTap.pressed ? "#2e2e38" : "transparent"
                    height: Math.round(root.u * 2.6)
                    radius: Math.round(root.u * 0.4)
                    width: ListView.view.width

                    Text {
                        color: root.textMain
                        elide: folderDialog.page === "list" ? Text.ElideLeft : Text.ElideRight
                        font.pixelSize: Math.round(root.f * 0.9)
                        text: parent.text
                        verticalAlignment: Text.AlignVCenter

                        anchors {
                            bottom: parent.bottom
                            left: parent.left
                            leftMargin: Math.round(root.u * 0.6)
                            right: removeIcon.left
                            rightMargin: Math.round(root.u * 0.4)
                            top: parent.top
                        }
                    }
                    TapHandler {
                        id: folderRowTap

                        onTapped: {
                            if (folderDialog.page === "browse")
                                folderDialog.browse(folderDialog.path + "/" + parent.text);
                        }
                    }
                    // list: remove the folder from the library (asks first)
                    DJ.PlayerIcon {
                        id: removeIcon

                        color: folderDialog.removeAsk === parent.text ? "#ff6a6a" : root.textDim
                        height: Math.round(root.u * 1.1)
                        name: "close"
                        visible: folderDialog.page === "list"
                        width: visible ? height : 0

                        anchors {
                            right: parent.right
                            rightMargin: Math.round(root.u * 0.6)
                            verticalCenter: parent.verticalCenter
                        }
                        TapHandler {
                            margin: root.u * 0.5
                            onTapped: {
                                const path = removeIcon.parent.text;
                                if (folderDialog.removeAsk !== path) {
                                    folderDialog.removeAsk = path;
                                    return;
                                }
                                Mixxx.Library.removeLibraryDirectory(path);
                                folderDialog.openList();
                                root.libraryChanged();
                            }
                        }
                    }
                }
            }
            Text {
                color: "#ff9a6a"
                font.pixelSize: Math.round(root.f * 0.8)
                text: folderDialog.removeAsk !== "" ? "Zum Entfernen noch einmal auf \u00d7 tippen (die Dateien bleiben)." : folderDialog.message
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
            }
            Row {
                anchors.right: parent.right
                spacing: Math.round(root.u * 0.5)

                Repeater {
                    model: folderDialog.page === "list"
                           ? [{ t: "Schließen", a: "close" }, { t: "Ordner hinzufügen", a: "add" }]
                           : [{ t: "Abbrechen", a: "list" }, { t: "Diesen Ordner nehmen", a: "take" }]

                    Rectangle {
                        required property var modelData
                        readonly property bool main: modelData.a === "add" || modelData.a === "take"

                        color: main ? (folderButtonTap.pressed ? Qt.darker(root.accent, 1.2) : root.accent) : (folderButtonTap.pressed ? "#33333d" : "transparent")
                        height: Math.round(root.u * 2.4)
                        radius: height / 2
                        width: folderButtonText.implicitWidth + Math.round(root.u * 2)

                        Text {
                            id: folderButtonText

                            anchors.centerIn: parent
                            color: parent.main ? "#111111" : "#e0e0e6"
                            font.pixelSize: Math.round(root.f * 0.9)
                            font.weight: parent.main ? Font.DemiBold : Font.Normal
                            text: parent.modelData.t
                        }
                        TapHandler {
                            id: folderButtonTap

                            onTapped: {
                                const a = parent.modelData.a;
                                if (a === "close")
                                    folderDialog.close();
                                else if (a === "add")
                                    folderDialog.browse(folderDialog.ownStorage.path);
                                else if (a === "list")
                                    folderDialog.openList();
                                else
                                    folderDialog.addHere();
                            }
                        }
                    }
                }
            }
        }
    }
    // Library folders were added or removed: show the device's tracks again (after the scan).
    function libraryChanged() {
        if (!root.host)
            return;
        root.host.chooseSource("TABLET", root.deviceName());
        Qt.callLater(() => root.selectTab(root.tab));
    }
    Connections {
        // The scan of new folders ended: show the tracks it found.
        function onLibraryScanActiveChanged() {
            // New or moved files: find the tracks of the computer among them again.
            if (!Mixxx.Library.libraryScanActive && !Mixxx.PcSync.serverAvailable)
                Mixxx.PcSync.rematch();
            if (!Mixxx.Library.libraryScanActive && root.visible && root.host && root.host.chosenSource === "TABLET")
                Qt.callLater(() => root.selectTab(root.tab));
        }

        target: Mixxx.Library
        ignoreUnknownSignals: true
    }
}
