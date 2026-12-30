import "../AdvSettings"
import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import "Kit.js" as Kit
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
    // PREPARATION mode: a deck above the library (PrepDeck); a track is loaded, not played.
    property bool prep: false
    readonly property var browse: lib ? lib.browse : null
    readonly property var tracklist: browse ? browse.tracklist : null

    readonly property bool wide: width > height
    // Phone and tablet: from the screen size. Computer: not larger than about 4 mm, the player
    // is made for a hand-held screen and would be huge in a full-screen window.
    readonly property real u: Qt.platform.os === "android" ? Math.max(8, Math.min(width, height) / 28) : Math.max(8, Math.min(Math.min(width, height) / 28, Screen.pixelDensity * 4.2))
    // Font unit: text larger than the layout unit (easy to read in the hand).
    readonly property real f: u * 1.35

    // Android: room for the system keys at the bottom (the music player shows them).
    readonly property real navInset: Qt.platform.os === "android" ? root.SafeArea.margins.bottom : 0
    // Height of the Android status bar (time, battery) at the top; the app draws behind it.
    readonly property real topInset: Qt.platform.os === "android" ? root.SafeArea.margins.top : 0
    // The same for popups: they cover the whole window, while the window may already keep its
    // content (and this view) clear of the system bars (the insets above are 0 then).
    readonly property real popupTopInset: Qt.platform.os === "android" && Overlay.overlay
        ? Math.max(root.topInset, Overlay.overlay.SafeArea.margins.top) : root.topInset
    readonly property real popupNavInset: Qt.platform.os === "android" && Overlay.overlay
        ? Math.max(root.navInset, Overlay.overlay.SafeArea.margins.bottom) : root.navInset

    // ---- computer: a desktop player (side bar, track table, bar at the bottom) ----
    readonly property bool desktop: Qt.platform.os !== "android" && Qt.platform.os !== "ios"
    // Computer: the user drags the right edge of the sidebar (in units, saved).
    property real sideUnits: {
        const v = Number(Mixxx.Config.androidSetting("player_side_width", ""));
        return v >= 9 && v <= 32 ? v : 15;
    }
    readonly property real sideWidth: desktop ? Math.round(u * sideUnits) : 0
    // PREPARATION: no bar at the bottom (its buttons are at the top of the deck).
    readonly property real barHeight: desktop && !prep ? Math.round(u * 6.2) : 0
    // The columns of the track table for a row `w` wide: widths and x of each.
    // Computer: the columns of the table (a right click on the column names chooses them).
    readonly property var tableColumnChoices: [
        { id: "waveform", t: "Waveform" },
        { id: "artist", t: "Artist" }, { id: "album", t: "Album" }, { id: "genre", t: "Genre" },
        { id: "year", t: "Year" }, { id: "bpm", t: "BPM" }, { id: "key", t: "Key" },
        { id: "time", t: "Time" }, { id: "rating", t: "Rating" }, { id: "added", t: "Date added" },
        { id: "created", t: "Date created" }, { id: "comment", t: "Comment" }]
    property var tableCols: listSetting("player_table_cols", "artist,album,genre,bpm,key,time,rating")
    function toggleTableColumn(id) {
        const cols = root.tableCols.slice();
        const i = cols.indexOf(id);
        if (i >= 0)
            cols.splice(i, 1);
        else
            cols.push(id);
        // A hidden column does not sort either (nothing would show why).
        if (i >= 0 && root.sortColumn === id)
            root.setSort("");
        root.tableCols = cols;
        Mixxx.Config.setAndroidSetting("player_table_cols", cols.join(","));
    }
    // Sorting. Phone: the button above the list (sortMenu). Computer: a click on a column name ("added:desc"; "" = by number: artist
    // and title, in a playlist its own order). By number is the standard: at every start, and
    // each time a playlist is opened.
    readonly property bool inPlaylist: root.tab === "playlists" && !root.searchOpen
    property string librarySort: ""
    property string playlistSort: ""
    onPcPlaylistChanged: {
        root.playlistSort = "";
        root.endReorder();
    }
    onTabChanged: root.endReorder()
    onSearchOpenChanged: root.endReorder()
    readonly property string sortState: root.inPlaylist ? root.playlistSort : root.librarySort
    readonly property string sortColumn: root.sortState.split(":")[0]
    readonly property bool sortDescending: root.sortState.endsWith(":desc")
    function setSort(state) {
        if (root.inPlaylist) {
            root.playlistSort = state;
        } else {
            root.librarySort = state;
        }
        pcTrackView.positionViewAtBeginning();
    }
    // A click: up, down, back to the order of the list (dates, stars and years: newest / most
    // first). "#" goes back at once.
    function clickColumn(id) {
        if (id === "num") {
            root.setSort("");
            return;
        }
        if (id === "waveform")
            return;
        const first = ["added", "created", "rating", "year"].indexOf(id) >= 0 ? "desc" : "asc";
        const second = first === "asc" ? "desc" : "asc";
        if (root.sortColumn !== id)
            root.setSort(id + ":" + first);
        else if (root.sortState === id + ":" + first)
            root.setSort(id + ":" + second);
        else
            root.setSort("");
    }
    function sortedTracks(list, state) {
        const column = state.split(":")[0];
        const down = state.endsWith(":desc");
        const numbers = { year: "year", bpm: "bpm", time: "duration", rating: "rating" };
        const dates = column === "added" || column === "created";
        const rows = list.map((t, i) => {
            // What was changed in FLXXX3. Not through fieldOf(): it would sort (and scroll to
            // the top) again with every change of any track.
            const n = t.url ? Mixxx.TrackNotes.note(t.url) : null;
            let v;
            if (numbers[column]) {
                v = Number((column === "rating" && n && n.rating !== undefined ? n.rating
                    : column === "year" && n && n.fields && n.fields.year !== undefined ? n.fields.year : t[numbers[column]]) || 0);
            } else if (column === "file") {
                v = root.fileNameOf(t.url);
            } else if (column === "key") {
                // "8A" before "10A".
                v = root.keyTextOf(t);
                const m = /^(\d+)(.*)$/.exec(v);
                v = m ? m[1].padStart(2, "0") + m[2].toUpperCase() : v;
            } else if (column === "comment") {
                v = String((n && n.comment !== undefined ? n.comment : t.comment) || "");
            } else {
                v = String((n && n.fields && n.fields[column] !== undefined ? n.fields[column] : t[column]) || "").trim();
            }
            return { t: t, v: v, i: i };
        });
        rows.sort((a, b) => {
            // Nothing in this column: always at the end.
            if (!a.v !== !b.v)
                return a.v ? -1 : 1;
            let d = 0;
            if (numbers[column])
                d = a.v - b.v;
            else if (dates || column === "key")
                d = a.v < b.v ? -1 : (a.v > b.v ? 1 : 0);
            else
                d = a.v.localeCompare(b.v);
            return d !== 0 ? (down ? -d : d) : a.i - b.i;
        });
        return rows.map(r => r.t);
    }
    // "2026-05-21…" as 21.05.2026.
    function dateText(value) {
        const m = /^(\d{4})-(\d{2})-(\d{2})/.exec(String(value || ""));
        return m ? m[3] + "." + m[2] + "." + m[1] : "";
    }
    // Size of the rows in the library (the three "A" next to the search): their height and text.
    property string rowSize: Mixxx.Config.androidSetting("player_row_size", "m")
    function setRowSize(size) {
        root.rowSize = size;
        Mixxx.Config.setAndroidSetting("player_row_size", size);
    }
    // The phone a step larger than the computer.
    readonly property real rowScale: root.desktop ? (rowSize === "s" ? 0.68 : (rowSize === "l" ? 1 : 0.82))
                                                  : (rowSize === "s" ? 0.82 : (rowSize === "l" ? 1.22 : 1))
    readonly property real lu: u * rowScale
    readonly property real lf: f * rowScale
    // ---- computer: the columns of the track table ----
    // Every column has its own width (in row units, the user drags it in the header); the last
    // column shown takes the rest of the row. Too narrow a window: all get narrower alike.
    // The order is the user's (drag a column name); columns hidden now keep their place.
    readonly property var columnStandard: ["title", "waveform", "artist", "album", "genre", "year", "bpm", "key", "time", "rating", "added", "created", "comment"]
    property var columnOrder: {
        const stored = root.listSetting("player_col_order", "");
        // New since: behind the title, not at the end.
        if (stored.length > 1 && stored.indexOf("waveform") < 0)
            stored.splice(stored.indexOf("title") + 1, 0, "waveform");
        return root.fullOrder(stored, root.columnStandard);
    }
    // A stored order: without unknown and double names, what is missing goes to the end.
    function fullOrder(stored, all) {
        const known = stored.filter((k, i) => all.indexOf(k) >= 0 && stored.indexOf(k) === i);
        return known.concat(all.filter(k => known.indexOf(k) < 0));
    }
    function setColumnOrder(order) {
        root.columnOrder = root.fullOrder(order, root.columnStandard);
        Mixxx.Config.setAndroidSetting("player_col_order", root.columnOrder.join(","));
    }
    // Moves a column in front of the column `before` ("" = to the end).
    function moveColumn(id, before) {
        if (id === before)
            return;
        const order = root.columnOrder.filter(k => k !== id);
        const i = before === "" ? -1 : order.indexOf(before);
        order.splice(i < 0 ? order.length : i, 0, id);
        root.setColumnOrder(order);
    }
    readonly property var columnDefaults: ({ title: 16, waveform: 14, artist: 11, album: 9, genre: 7, year: 3.8, bpm: 4.2, key: 3.8, time: 4.0, rating: 5.6, added: 5.6, created: 6.2, comment: 12 })
    property var colWidths: root.widthsFrom("player_col_widths")
    function widthsFrom(setting) {
        const o = {};
        String(Mixxx.Config.androidSetting(setting, "")).split(";").forEach(p => {
            const kv = p.split("=");
            if (kv.length === 2 && Number(kv[1]) > 0)
                o[kv[0]] = Number(kv[1]);
        });
        return o;
    }
    // The tag view has its own columns (only what can be edited) and widths.
    readonly property var tagColumns: ["file", "title", "artist", "album", "genre", "year", "rating", "comment"]
    readonly property var tagDefaults: ({ file: 17, title: 14, artist: 11, album: 9, genre: 7, year: 3.8, rating: 5.6, comment: 10 })
    property var tagWidths: root.widthsFrom("player_tag_widths")
    // Every column there is, in the order on the screen (the hidden ones have no width).
    readonly property var allColumns: root.tagShown ? root.tagColumns.concat(root.columnOrder.filter(k => root.tagColumns.indexOf(k) < 0)) : root.columnOrder.concat(["file"])
    function columnUnits(k) {
        return root.tagShown ? root.tagWidths[k] || root.tagDefaults[k] : root.colWidths[k] || root.columnDefaults[k];
    }
    function saveColumnWidths() {
        const o = root.tagShown ? root.tagWidths : root.colWidths;
        Mixxx.Config.setAndroidSetting(root.tagShown ? "player_tag_widths" : "player_col_widths", Object.keys(o).map(x => x + "=" + o[x].toFixed(3)).join(";"));
    }
    // The right edge of the column `k` moved by `dx`, from the columns `start` (as they were
    // shown when the drag began). Everything left of the edge stays. To the right the columns
    // keep their width and the last one gives or takes the room; has it none left, the next
    // columns with more than their standard width do. Then the edge stops.
    function dragColumn(start, k, dx) {
        const u = root.lu;
        const vis = root.shownColumns();
        const at = vis.indexOf(k);
        const last = vis.length - 1;
        if (at < 0 || at === last)
            return;
        const px = {};
        vis.forEach(x => px[x] = start[x]);
        let need = Math.max(Math.round(u * 2.2), Math.round(start[k] + dx)) - start[k];
        px[k] += need;
        if (need > 0) {
            need -= Math.min(need, Math.max(0, Math.floor(start[vis[last]] - u * root.lastColumnMin) - 1));
            for (let i = at + 1; i < last && need > 0; ++i) {
                const spare = Math.min(need, Math.max(0, start[vis[i]] - Math.round(u * (root.tagShown ? root.tagDefaults : root.columnDefaults)[vis[i]])));
                px[vis[i]] -= spare;
                need -= spare;
            }
            px[k] -= need;
        }
        // As shown: also when all were narrower than set (a small window).
        const o = Object.assign({}, root.tagShown ? root.tagWidths : root.colWidths);
        for (let i = 0; i < last; ++i)
            o[vis[i]] = px[vis[i]] / u;
        if (root.tagShown)
            root.tagWidths = o;
        else
            root.colWidths = o;
    }
    // The last column keeps at least this much.
    readonly property real lastColumnMin: 4
    // (The waveform only in PREPARATION.)
    function shownColumns() {
        if (root.tagShown)
            return root.tagColumns;
        return root.columnOrder.filter(k => k === "title" || (root.tableCols.indexOf(k) >= 0 && (k !== "waveform" || root.prep)));
    }
    function columns(w) {
        const u = root.lu;
        const vis = root.shownColumns();
        const last = vis[vis.length - 1];
        const c = { num: Math.round(u * 2.6) };
        let others = 0;
        for (const k of vis) {
            if (k !== last)
                others += u * root.columnUnits(k);
        }
        // Too little room for the last column: all others get narrower alike.
        const minLast = u * root.lastColumnMin;
        const room = w - c.num - minLast;
        const scale = others > room && others > 0 ? Math.max(0.2, room / others) : 1;
        let used = c.num;
        for (const k of root.allColumns) {
            c[k] = vis.indexOf(k) >= 0 && k !== last ? Math.round(u * root.columnUnits(k) * scale) : 0;
            used += c[k];
        }
        c[last] = Math.max(0, Math.round(w - used));
        c.last = last;
        c.scale = scale;
        let x = 0;
        for (const k of ["num"].concat(root.allColumns)) {
            c[k + "X"] = x;
            x += c[k];
        }
        return c;
    }
    // The big title of the desktop header ("tracks", "playlists", a playlist name).
    function desktopTitle() {
        const t = root.headerTitle();
        if (t === "Library" && root.tab === "check")
            return "Library check";
        if (t === "Library") {
            const tab = root.tabs.find(x => x.id === root.tab);
            return tab ? tab.t : "Library";
        }
        return t;
    }
    function tabIcon(id) {
        return { tracks: "note", playlists: "list", artists: "person", albums: "disc", folders: "folder", history: "clock", queue: "list" }[id] || "note";
    }

    // ---- colours ----
    // Black background (test), soft colours, the letter tiles only tinted.
    readonly property color bg: "#000000"
    // Computer: cards a little transparent (the background shows through).
    readonly property color card: Qt.rgba(1, 1, 1, 0.07)
    readonly property color textMain: "#ececf1"
    readonly property color textDim: "#a6a6b0"
    readonly property var palette: ["#f0915a", "#e8697f", "#ad8cf0", "#6f9ff0", "#4cbfb0", "#6cc58b", "#dcbb5a", "#e07fb5"]
    // The background of a letter tile: its colour, only a little of it.
    function tileColor(c) {
        return Qt.rgba(c.r, c.g, c.b, 0.2);
    }
    function colorFor(info) {
        const text = info ? String(info.artist || "") + String(info.title || "") : "";
        let h = 0;
        for (let i = 0; i < text.length; ++i)
            h = (h * 31 + text.charCodeAt(i)) >>> 0;
        return root.palette[h % root.palette.length];
    }
    // White, orange, black and greys (computer and phone alike).
    readonly property color accent: "#ff7a1a"

    function timeText(seconds) {
        if (!(seconds > 0))
            return "0:00";
        const s = Math.round(seconds);
        return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0");
    }

    color: root.desktop ? "transparent" : bg

    // The blurred cover / orange glow behind the slightly transparent panels (the phone
    // without the Qt5Compat effects).
    Loader {
        anchors.fill: parent
        // Computer: see-through after Utility > Window > Transparency (the system blurs what
        // is behind the window).
        opacity: root.desktop ? root.windowOpacity : 1
        source: root.desktop ? "PlayerBackdrop.qml" : "PlayerGlow.qml"

        onLoaded: item.player = root
    }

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
    readonly property var tabs: root.pcSource ? [
        { id: "tracks", t: "All Tracks" }, { id: "playlists", t: "Playlists" }, { id: "artists", t: "Artists" },
        { id: "albums", t: "Albums" }, { id: "queue", t: "Queue" }, { id: "history", t: "History" }] : [
        { id: "tracks", t: "All Tracks" }, { id: "playlists", t: "Playlists" }, { id: "artists", t: "Artists" },
        { id: "albums", t: "Albums" }, { id: "folders", t: "Folders" }, { id: "queue", t: "Queue" }, { id: "history", t: "History" }]
    // Sections of the library that are shown (right click on the sidebar / hold the tabs).
    property var hiddenTabs: String(Mixxx.Config.androidSetting("player_hidden_tabs", "")).split(",").filter(s => s !== "")
    readonly property var shownTabs: {
        const shown = root.tabs.filter(t => root.hiddenTabs.indexOf(t.id) < 0);
        return shown.length > 0 ? shown : root.tabs;
    }
    function toggleTabShown(id) {
        let hidden = root.hiddenTabs.slice();
        if (hidden.indexOf(id) >= 0) {
            hidden = hidden.filter(h => h !== id);
        } else {
            // At least one stays.
            if (root.tabs.filter(t => hidden.indexOf(t.id) < 0 && t.id !== id).length === 0)
                return;
            hidden.push(id);
        }
        root.hiddenTabs = hidden;
        Mixxx.Config.setAndroidSetting("player_hidden_tabs", hidden.join(","));
        if (hidden.indexOf(root.tab) >= 0)
            root.selectTab(root.shownTabs[0].id);
    }
    property bool searchOpen: false
    // A playlist, artist, album or folder is open: its name in the header (with a back arrow).
    property string detail: ""
    property int listRevision: 0

    // ---- source PC: the Rekordbox collection fetched from the computer (WLAN SYNC) ----
    // The tracks play from the matching files of this device. Titles, artists and albums show
    // only tracks that are here; a playlist shows all of its tracks, the missing ones dimmed.
    // Computer with rekordbox: always the one library (music folders of FLXXX3 with what
    // rekordbox knows about the files, and the rekordbox playlists); no source to choose.
    // Phone: also one library (the tracks of the computer found here and the files of the
    // phone the computer does not know); a USB stick can still be opened as its own source.
    readonly property bool oneLibrary: root.desktop ? Mixxx.PcSync.playlistsEditable : true
    property bool pcSource: !root.desktop || root.oneLibrary || (Mixxx.Config.androidSetting("player_pc_source", "0") === "1" && Mixxx.PcSync.trackCount > 0)
    onOneLibraryChanged: {
        if (root.oneLibrary && !root.pcSource)
            root.pcSource = true;
    }
    Timer {
        // Computer: read the library at the start (rekordbox and the music folders).
        interval: 200
        running: root.desktop
        onTriggered: {
            Mixxx.PcSync.loadLocalCollection();
            if (root.oneLibrary)
                root.pcSource = true;
        }
    }
    property var pcStack: []       // open playlist folders: [{ name, path, children }]
    property string pcPlaylist: "" // path of the open playlist
    property string pcValue: ""    // open artist / album
    property string pcSearch: ""
    // ---- playlists of the rekordbox library (master.db): favourites and changes ----
    // Favourite playlists (ids): shown in the song screen, one tap puts the track in.
    property var favPlaylists: String(Mixxx.Config.androidSetting("player_fav_playlists", "")).split(",").filter(s => s !== "")
    function isFavourite(id) {
        if (!id)
            return false;
        const real = Mixxx.PcSync.resolvePlaylistId(id);
        return root.favPlaylists.some(f => f === id || Mixxx.PcSync.resolvePlaylistId(f) === real);
    }
    function toggleFavourite(id) {
        if (!id)
            return;
        const real = Mixxx.PcSync.resolvePlaylistId(id);
        let list = root.favPlaylists.map(f => Mixxx.PcSync.resolvePlaylistId(f));
        if (list.indexOf(real) >= 0)
            list = list.filter(f => f !== real);
        else
            list.push(real);
        root.favPlaylists = list;
        Mixxx.Config.setAndroidSetting("player_fav_playlists", list.join(","));
    }
    // The favourites that still exist: [{ id, name, count }].
    readonly property var favEntries: {
        root.listRevision;
        const all = Mixxx.PcSync.playlistList();
        const out = [];
        for (const f of root.favPlaylists) {
            const real = Mixxx.PcSync.resolvePlaylistId(f);
            const p = all.find(e => !e.folder && (e.id === real || e.id === f));
            if (p)
                out.push({ id: p.id, name: p.name, count: p.count });
        }
        return out;
    }
    // The playlist a track was put into last (PREPARATION, phone: a long press on +).
    function rememberPlaylist(id) {
        Mixxx.Config.setAndroidSetting("player_last_playlist", Mixxx.PcSync.resolvePlaylistId(id));
    }
    function lastPlaylist() {
        const id = Mixxx.PcSync.resolvePlaylistId(String(Mixxx.Config.androidSetting("player_last_playlist", "")));
        return id === "" ? null : (Mixxx.PcSync.playlistList().find(e => !e.folder && e.id === id) || null);
    }
    function openPlaylistPicker(trackId, title) {
        playlistPicker.openFor(trackId, title);
    }
    function playlistEditable(entry) {
        return root.pcSource && root.tab === "playlists" && Mixxx.PcSync.playlistsEditable && !!entry && !entry.isNew && !!entry.id;
    }
    // The track for the rekordbox playlists ("" if it cannot go into them). Tracks of the music
    // folders rekordbox does not know yet ("fx:") are marked: they go into the rekordbox
    // playlist once rekordbox knows the file. Files only on the phone ("ph:") cannot.
    function rekordboxIdOf(info) {
        if (!info)
            return "";
        root.listRevision;
        if (info.match !== undefined && info.id)
            return /^ph:/.test(String(info.id)) ? "" : String(info.id);
        return Mixxx.PcSync.trackIdForUrl(String(info.url || ""));
    }
    // Text about playlist changes not yet in rekordbox ("" when there are none).
    readonly property string changesText: {
        const n = Mixxx.PcSync.pendingChanges;
        const state = Mixxx.PcSync.changesState;
        if (n === 0)
            return "";
        const what = n === 1 ? "1 playlist change" : n + " playlist changes";
        if (Mixxx.PcSync.serverAvailable) {
            if (state === "confirm")
                return what + (n === 1 ? " waits" : " wait") + " for your OK – click to check them";
            if (state === "waiting")
                return what + " – saved in rekordbox once it is closed";
            if (state !== "")
                return what + " not saved: " + state;
            // Written only with EXPORT TO REKORDBOX (ADVANCED SETTINGS > LIBRARY).
            return what + " not in rekordbox yet";
        }
        if (state === "sending")
            return what + " – sending to the PC …";
        if (state !== "")
            return what + " not sent: " + state;
        return what + " – sent to the PC when connected";
    }

    function pcSourceName() {
        if (root.oneLibrary)
            return "Library";
        return Mixxx.PcSync.serverAvailable ? "rekordbox library" : (Mixxx.PcSync.pcName || "PC") + " (rekordbox)";
    }
    function setPcSource(on) {
        if (on)
            Mixxx.PcSync.loadLocalCollection();
        root.pcSource = on;
        Mixxx.Config.setAndroidSetting("player_pc_source", on ? "1" : "0");
        if (!on && root.tab === "folders")
            root.tab = "tracks";
    }
    readonly property var pcAll: {
        root.listRevision;
        Mixxx.PcSync.matchedCount;
        return root.pcSource ? Mixxx.PcSync.playlistTracks("") : [];
    }
    readonly property var pcTracks: {
        root.listRevision;
        if (!root.pcSource)
            return [];
        let list;
        if (root.sideTree && root.tab === "playlists" && root.pcPlaylist === "" && !root.searchOpen)
            return [];
        if (root.tab === "playlists" && root.pcPlaylist !== "" && !root.searchOpen) {
            list = Mixxx.PcSync.playlistTracks(root.pcPlaylist);
        } else {
            list = root.pcAll.filter(t => t.url !== "");
            if (root.pcValue !== "" && !root.searchOpen)
                list = list.filter(t => (root.tab === "albums" ? t.album : t.artist) === root.pcValue);
            if (root.tab === "tracks" || root.searchOpen)
                list = list.slice().sort((a, b) => (a.artist + a.title).localeCompare(b.artist + b.title));
        }
        // The number belongs to the track: its place in the playlist (or in the library), also
        // when the list is sorted by something else or searched.
        list = list.map((t, i) => Object.assign({}, t, { number: i + 1 }));
        if (root.searchOpen && root.pcSearch.trim() !== "") {
            const words = root.pcSearch.toLowerCase().split(/\s+/).filter(w => w !== "");
            list = list.filter(t => {
                const text = (t.title + " " + t.artist + " " + t.album + " " + t.genre + " " + t.comment).toLowerCase();
                return words.every(w => text.indexOf(w) >= 0);
            });
        }
        return root.sortState !== "" ? root.sortedTracks(list, root.sortState) : list;
    }
    // The playlists as a tree in the order of rekordbox: an open folder shows its folders and
    // playlists right below it, the others stay in view. New playlists and folders: menu of an
    // entry (right click / hold) or of the free space. Computer: also in the other sections
    // while tracks are dragged (to drop them on a playlist).
    readonly property bool treeForDrag: root.desktop && root.dragging && Mixxx.PcSync.playlistsEditable
    readonly property var playlistEntries: {
        root.listRevision;
        if (!root.pcSource || (root.tab !== "playlists" && !root.treeForDrag))
            return [];
        root.openFolders;
        const out = [];
        const add = (nodes, depth, parentId) => {
            const siblings = nodes.map(n => n.id || "");
            for (const node of nodes) {
                const n = { label: node.name, id: node.id || "", path: node.path, folder: node.folder, children: node.children || [], count: node.count, depth: depth, parentId: parentId, siblings: siblings };
                n.isFolder = !!n.folder;
                n.key = "pc:" + (n.id || n.path);
                n.open = n.isFolder && !!root.openFolders[n.key];
                out.push(n);
                if (n.open)
                    add(n.children, depth + 1, n.id);
            }
        };
        add(Mixxx.PcSync.playlistTree(), 0, "");
        return out;
    }
    readonly property var pcEntries: {
        root.listRevision;
        if (!root.pcSource)
            return [];
        if (root.tab === "playlists")
            return root.playlistEntries;
        // Artists or albums of the tracks that are on this device.
        const key = root.tab === "albums" ? "album" : "artist";
        const counts = {};
        for (const t of root.pcAll) {
            if (t.url === "" || !t[key])
                continue;
            counts[t[key]] = (counts[t[key]] || 0) + 1;
        }
        return Object.keys(counts).sort((a, b) => a.localeCompare(b)).map(v => ({ value: v, label: v, count: counts[v] }));
    }

    // ---- listening history (all sources): the last 500 tracks heard ----
    readonly property bool historyTab: root.tab === "history" && !root.searchOpen
    // The queue: the tracks that were started from a list and those put in later.
    readonly property bool queueTab: root.tab === "queue" && !root.searchOpen
    // Computer: the check of the library (what rekordbox and the music folders do not share).
    readonly property bool checkTab: root.tab === "check" && !root.searchOpen
    readonly property bool specialTab: root.queueTab || root.checkTab
    property int historyRevision: 0
    readonly property var historyTracks: {
        root.historyRevision;
        return root.historyTab ? Mixxx.TrackNotes.history() : [];
    }
    Connections {
        function onHistoryChanged() {
            root.historyRevision++;
        }

        target: Mixxx.TrackNotes
    }
    // "today 14:32", "yesterday 21:05", "3.12. 18:40"
    function playedText(ms) {
        const d = new Date(ms);
        const now = new Date();
        const time = d.toLocaleTimeString(Qt.locale("en_GB"), "HH:mm");
        const day = new Date(now.getFullYear(), now.getMonth(), now.getDate()).getTime();
        if (ms >= day)
            return "today " + time;
        if (ms >= day - 86400000)
            return "yesterday " + time;
        return d.getDate() + "." + (d.getMonth() + 1) + ". " + time;
    }
    // A track counts as heard after 30 seconds (or half of a short track).
    property bool historyAdded: false
    function noteHeard() {
        if (!root.active || root.prep || root.historyAdded || !root.current)
            return;
        const seconds = positionProxy.value * durationProxy.value;
        if (seconds < Math.min(30, durationProxy.value / 2))
            return;
        root.historyAdded = true;
        const c = root.current;
        Mixxx.TrackNotes.addHistory({ url: String(c.url || ""), title: c.title || "", artist: c.artist || "",
            album: c.album || "", genre: c.genre || "", duration: c.duration || durationProxy.value });
    }
    // The list shown in the tracks view of PC source and history.
    readonly property var simpleList: root.historyTab ? root.historyTracks : root.pcTracks

    // Computer, rekordbox library: the playlists stay as a tree in the sidebar; the list on the
    // right always shows songs (of the chosen playlist, or all songs inside the chosen folder).
    readonly property bool sideTree: root.desktop && root.pcSource
    // "Playlists" clicked again: the tree is closed (the songs on the right stay).
    property bool sideTreeShown: true
    readonly property bool showTracks: {
        if (root.searchOpen || root.tab === "tracks" || root.tab === "history")
            return true;
        if (root.sideTree && root.tab === "playlists")
            return true;
        if (root.pcSource)
            return root.tab === "playlists" ? root.pcPlaylist !== "" : root.pcValue !== "";
        if (root.tab === "playlists")
            return root.detail !== "";
        if (!root.browse)
            return false;
        return root.browse.drillValue !== "";
    }
    readonly property var entries: {
        root.listRevision;
        if (root.tab === "queue" || root.tab === "check")
            return [];
        if (root.pcSource)
            return root.pcEntries;
        if (!root.browse)
            return [];
        if (root.tab === "playlists")
            return root.localPlaylistTree();
        if (root.tab === "folders")
            return root.localFolderTree();
        return root.browse.values || [];
    }
    // ---- folders and playlist folders open as a tree (the other entries stay in view) ----
    // Keys of the open folders.
    property var openFolders: ({})
    // ---- rekordbox playlists: make new ones, move them ----
    // Computer: a menu opens where it was clicked (in the window); phone: in the middle.
    function openMenuAt(menu, item, mx, my) {
        if (root.desktop && item) {
            const p = item.mapToItem(Overlay.overlay, mx, my);
            menu.atX = p.x;
            menu.atY = p.y;
        } else {
            menu.atX = -1;
            menu.atY = -1;
        }
        menu.open();
    }
    // Computer: dragging a playlist or folder in the tree of the sidebar. The target: before or
    // after a row, or into a folder.
    property var treeDrag: null
    property int treeScroll: 0 // -1 up, 1 down, while dragging at the edge
    Timer {
        interval: 30
        repeat: true
        running: (root.treeDrag !== null || root.treeForDrag) && root.treeScroll !== 0
        onTriggered: {
            if (root.desktop) {
                const max = Math.max(0, sideFlick.contentHeight - sideFlick.height);
                sideFlick.contentY = Math.max(0, Math.min(max, sideFlick.contentY + root.treeScroll * root.u * 0.4));
                if (root.treeForDrag)
                    root.updateTrackDrop();
                return;
            }
            // Phone: the list of playlists.
            const top = entryView.originY - entryView.topMargin;
            const bottom = Math.max(top, entryView.originY + entryView.contentHeight + entryView.bottomMargin - entryView.height);
            entryView.contentY = Math.max(top, Math.min(bottom, entryView.contentY + root.treeScroll * root.u * 0.5));
            entryDragTick.restart();
        }
    }
    property string treeDropId: ""
    property string treeDropMode: "" // "before", "after", "into"
    property string treeDropParent: ""
    property string treeDropBefore: ""
    // Is `id` the dragged entry or inside it (a folder cannot go into itself)?
    function insideDragged(id) {
        if (!root.treeDrag)
            return false;
        const parents = {};
        for (const e of root.pcEntries)
            parents[e.id] = e.parentId || "";
        let cur = id;
        for (let n = 0; cur && n < 64; n++) {
            if (cur === root.treeDrag.id)
                return true;
            cur = parents[cur];
        }
        return false;
    }
    function clearTreeDrop() {
        root.treeDropId = "";
        root.treeDropMode = "";
    }
    function updateTreeDrop(row, mx, my) {
        const col = row.parent;
        const p = row.mapToItem(col, mx, my);
        // Near the top / bottom edge of the sidebar: it scrolls.
        const f = row.mapToItem(sideFlick, mx, my);
        const edge = root.u * 1.5;
        root.treeScroll = f.y > sideFlick.height - edge ? 1 : (f.y < edge ? -1 : 0);
        // Outside the sidebar: no target (letting go there does nothing).
        if (p.x < -root.u || p.x > col.width + root.u || f.y < 0 || f.y > sideFlick.height) {
            root.clearTreeDrop();
            return;
        }
        const target = col.childAt(col.width / 2, p.y);
        if (!target || !target.isTreeRow) {
            root.clearTreeDrop();
            return;
        }
        root.setTreeDrop(target, p.y - target.y);
    }
    // Phone: dragging a playlist or folder in the list (held, then moved).
    property var entryDragRow: null
    property point entryDragPoint: Qt.point(0, 0)
    function updateEntryDrop(row, mx, my) {
        root.entryDragRow = row;
        const p = row.mapToItem(entryView, mx, my);
        root.entryDragPoint = Qt.point(mx, my);
        const edge = root.u * 2.5;
        root.treeScroll = p.y > entryView.height - entryView.bottomMargin - edge ? 1 : (p.y < edge ? -1 : 0);
        const target = entryView.itemAt(entryView.width / 2, p.y + entryView.contentY);
        if (!target || !target.isTreeRow || p.y < 0 || p.y > entryView.height) {
            root.clearTreeDrop();
            return;
        }
        root.setTreeDrop(target, p.y + entryView.contentY - target.y);
    }
    Timer {
        // While the list scrolls under a held finger: the target again.
        id: entryDragTick

        interval: 1
        onTriggered: {
            if (root.entryDragRow && root.treeDrag)
                root.updateEntryDrop(root.entryDragRow, root.entryDragPoint.x, root.entryDragPoint.y);
        }
    }
    // The target row `target`, `y` from its top: before, after or into it.
    function setTreeDrop(target, y) {
        const t = target.modelData;
        const drag = root.treeDrag;
        const h = target.height;
        let mode;
        if (t.isFolder)
            mode = y < h * 0.25 ? "before" : (y > h * 0.75 && !t.open ? "after" : "into");
        else
            mode = y < h / 2 ? "before" : "after";
        if (root.insideDragged(t.id)) {
            root.clearTreeDrop();
            return;
        }
        let parentId = t.parentId || "";
        let before = "";
        if (mode === "into") {
            parentId = t.id;
        } else {
            const list = (t.siblings || []).filter(s => s !== drag.id);
            const i = list.indexOf(t.id);
            before = mode === "before" ? t.id : (i + 1 < list.length ? list[i + 1] : "");
            // Same place as now: nothing to do.
            const now = drag.siblings ? drag.siblings[drag.siblings.indexOf(drag.id) + 1] || "" : "";
            if (parentId === (drag.parentId || "") && before === now) {
                root.clearTreeDrop();
                return;
            }
        }
        if (mode === "into" && t.id === (drag.parentId || "")) {
            root.clearTreeDrop();
            return;
        }
        root.treeDropId = t.id;
        root.treeDropMode = mode;
        root.treeDropParent = parentId;
        root.treeDropBefore = before;
    }
    function finishTreeDrag() {
        const drag = root.treeDrag;
        if (drag && root.treeDropMode !== "") {
            Mixxx.PcSync.movePlaylist(drag.id, root.treeDropParent, root.treeDropBefore);
            if (root.treeDropMode === "into" && !root.openFolders["pc:" + root.treeDropParent])
                root.toggleFolder("pc:" + root.treeDropParent);
        }
        root.treeDrag = null;
        root.entryDragRow = null;
        root.treeScroll = 0;
        root.clearTreeDrop();
    }
    // New playlist / folder: inside a folder, next to (below) a playlist, or at the top level
    // (no entry).
    function newPlaylistAt(entry, folder) {
        const mode = folder ? "folder" : "playlist";
        if (!entry) {
            nameDialog.ask(mode, "", "", "", [], "");
        } else if (entry.isFolder) {
            nameDialog.ask(mode, entry.id, "", "", [], "");
        } else {
            const i = entry.siblings ? entry.siblings.indexOf(entry.id) : -1;
            const next = i >= 0 && i + 1 < entry.siblings.length ? entry.siblings[i + 1] : "";
            nameDialog.ask(mode, entry.parentId || "", "", "", [], next);
        }
    }
    function toggleFolder(key) {
        const open = Object.assign({}, root.openFolders);
        if (open[key])
            delete open[key];
        else
            open[key] = true;
        root.openFolders = open;
    }
    // The sub-folders of a folder of the source (with the number of tracks in them) and, when
    // it has tracks of its own as well, an entry for these.
    function folderChildren(path) {
        const children = {};
        let own = 0;
        const prefix = path + "/";
        root.browse.folderDirs.forEach(d => {
            const dir = String(d.value);
            if (dir === path) {
                own += d.count;
            } else if (dir.startsWith(prefix)) {
                const child = prefix + dir.substring(prefix.length).split("/")[0];
                children[child] = (children[child] || 0) + d.count;
            }
        });
        const names = Object.keys(children);
        names.sort((a, b) => root.browse.folderName(a).localeCompare(root.browse.folderName(b), undefined, { numeric: true, sensitivity: "base" }));
        const list = names.map(n => ({ value: n, count: children[n], tracksHere: false }));
        if (own > 0 && names.length > 0)
            list.push({ value: path, count: own, tracksHere: true });
        return list;
    }
    function localFolderTree() {
        root.openFolders;
        if (!root.browse.folderDirs || root.browse.folderDirs.length === 0)
            return root.browse.values || [];
        const out = [];
        const add = (path, depth) => {
            for (const e of root.folderChildren(path)) {
                e.depth = depth;
                e.isFolder = !e.tracksHere && root.browse.folderHasChildren(e.value);
                e.key = "dir:" + e.value;
                e.open = e.isFolder && !!root.openFolders[e.key];
                out.push(e);
                if (e.open)
                    add(e.value, depth + 1);
            }
        };
        add(root.browse.folderRoot, 0);
        return out;
    }
    function localPlaylistTree() {
        root.openFolders;
        const sb = root.browse.library ? root.browse.library.sidebar : null;
        const out = [];
        const add = (items, depth, prefix) => {
            for (const item of items) {
                const e = Object.assign({}, item);
                e.depth = depth;
                e.key = "pl:" + prefix + "/" + e.label;
                e.isFolder = !!sb && !!e.idx && sb.rowCount(e.idx) > 0;
                e.open = e.isFolder && !!root.openFolders[e.key];
                out.push(e);
                if (e.open) {
                    const kids = [];
                    for (let r = 0; r < sb.rowCount(e.idx); ++r) {
                        const idx = sb.index(r, 0, e.idx);
                        kids.push({ label: String(sb.data(idx, Qt.DisplayRole)), idx: idx, kind: "node" });
                    }
                    add(kids, depth + 1, prefix + "/" + e.label);
                }
            }
        };
        add(root.browse.treeItems.filter(item => item.kind === "node"), 0, "");
        return out;
    }
    function entryText(entry) {
        if (root.pcSource)
            return entry.label;
        if (root.tab === "playlists")
            return entry.label;
        if (root.tab === "folders")
            return entry.tracksHere ? "Tracks in this folder" : root.browse.folderName(entry.value);
        return String(entry.value);
    }
    function entryCount(entry) {
        if (entry.isNew)
            return "";
        if (root.pcSource && root.tab === "playlists") {
            if (!entry.folder)
                return entry.count + (entry.count === 1 ? " track" : " tracks");
            const folders = entry.children.filter(c => c.folder).length;
            const lists = entry.children.length - folders;
            const parts = [];
            if (folders > 0)
                parts.push(folders + (folders === 1 ? " folder" : " folders"));
            if (lists > 0 || folders === 0)
                parts.push(lists + (lists === 1 ? " Playlist" : " Playlists"));
            return parts.join(", ");
        }
        return entry.count !== undefined ? entry.count + (entry.count === 1 ? " track" : " tracks") : "";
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
    // The own storage of the device: "Phone" on a phone, "Tablet" on a tablet, else the name
    // the system gives (PC on Windows).
    function deviceName() {
        const name = Mixxx.DeviceStatus.tabletInfo().name || "";
        if (name === "PHONE")
            return "Phone";
        if (name !== "" && name !== "TABLET")
            return name;
        const shortSideMm = Math.min(Screen.width, Screen.height) / Math.max(1, Screen.pixelDensity);
        return shortSideMm < 100 ? "Phone" : "Tablet";
    }
    function sourceName() {
        if (root.pcSource)
            return root.pcSourceName();
        if (!root.host)
            return "";
        const kind = root.host.chosenSource;
        if (kind === "USB1" || kind === "USB2") {
            const info = Mixxx.DeviceStatus.stickInfo(kind === "USB1" ? 1 : 2);
            return info.label || kind;
        }
        return kind === "TABLET" ? (root.desktop ? "Music folders" : root.deviceName()) : "";
    }
    // All tracks of the source again (after a playlist was open).
    function showAllTracks() {
        if (root.lib.playlistOpen)
            root.host.chooseSource(root.host.chosenSource, root.lib.sourceTitle);
    }
    // The open list back to its first row.
    function scrollToTop() {
        [entryView, trackView, pcTrackView, queueView, checkList].forEach(v => {
            if (v.visible)
                v.positionViewAtBeginning();
        });
    }
    function selectTab(id) {
        if (id === "history" || id === "queue" || id === "check" || root.pcSource) {
            root.searchOpen = false;
            root.detail = "";
            root.pcStack = [];
            root.pcPlaylist = "";
            root.pcValue = "";
            root.tab = id;
            root.listRevision++;
            pcTrackView.positionViewAtBeginning();
            entryView.positionViewAtBeginning();
            return;
        }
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
        if (root.pcSource) {
            if (root.tab === "playlists") {
                if (entry.folder && !root.sideTree) {
                    root.toggleFolder(entry.key);
                    return;
                } else if (entry.folder) {
                    // Computer: the folder opens in the sidebar, its songs show on the right.
                    if (root.pcPlaylist === "id:" + entry.id || !entry.open)
                        root.toggleFolder(entry.key);
                    root.pcPlaylist = "id:" + entry.id;
                    root.detail = entry.label;
                } else {
                    root.pcPlaylist = entry.id ? "id:" + entry.id : entry.path;
                    root.detail = entry.label;
                }
            } else {
                root.pcValue = entry.value;
                root.detail = entry.value;
            }
            root.listRevision++;
            pcTrackView.positionViewAtBeginning();
            entryView.positionViewAtBeginning();
            return;
        }
        if (root.tab === "playlists") {
            const sb = root.browse.library ? root.browse.library.sidebar : null;
            if (entry.isFolder || entry.open) {
                root.toggleFolder(entry.key);
                return;
            }
            // Not known yet whether it is a folder: its children are read when it is opened.
            if (sb && entry.idx) {
                sb.activate(entry.idx);
                if (sb.rowCount(entry.idx) > 0) {
                    root.toggleFolder(entry.key);
                    return;
                }
            }
            // A playlist: its tracks (the tree stays as it is for BACK).
            const stack = root.browse.treeStack;
            root.browse.treeTap(entry);
            root.browse.treeStack = stack;
            root.detail = entry.label;
        } else if (root.tab === "folders") {
            if (entry.isFolder) {
                root.toggleFolder(entry.key);
                return;
            }
            root.browse.showFolderTracks(entry.value);
            root.detail = entry.tracksHere ? root.browse.folderName(entry.value) : root.browse.folderName(entry.value);
        } else {
            root.browse.drill(String(entry.value));
            root.detail = String(entry.value);
        }
        root.listRevision++;
        trackView.positionViewAtBeginning();
        entryView.positionViewAtBeginning();
    }
    // Breadcrumb of the open folders: -1 = top level of the playlists.
    function pcJump(level) {
        root.pcStack = root.pcStack.slice(0, level + 1);
        root.pcPlaylist = "";
        root.detail = "";
        root.listRevision++;
        entryView.positionViewAtBeginning();
    }
    readonly property bool showCrumbs: root.pcSource && !root.sideTree && root.tab === "playlists" && !root.searchOpen
        && (root.pcStack.length > 0 || root.pcPlaylist !== "")
    readonly property bool canGoBack: root.searchOpen || (root.detail !== "" && !(root.sideTree && root.tab === "playlists")) || (root.pcSource && !root.sideTree && root.tab === "playlists" && root.pcStack.length > 0)
        || (!root.pcSource && root.tab === "playlists" && root.browse && root.browse.treeStack.length > 0)
        || (!root.pcSource && root.tab === "folders" && root.browse && root.browse.drillValue !== "")
    function goBack() {
        if (root.searchOpen) {
            root.closeSearch();
            return;
        }
        if (root.pcSource) {
            if (root.pcPlaylist !== "" || root.pcValue !== "") {
                root.pcPlaylist = "";
                root.pcValue = "";
                root.detail = "";
            } else if (root.pcStack.length > 0) {
                root.pcStack = root.pcStack.slice(0, -1);
            }
            root.listRevision++;
            return;
        }
        if (root.tab === "playlists") {
            if (root.detail !== "")
                root.detail = "";
            else
                root.browse.treeBack();
        } else if (root.tab === "folders") {
            // From the tracks of a folder back to the tree.
            root.browse.drillValue = "";
            root.browse.baseSearch = "";
            root.browse.folderPath = root.browse.folderRoot;
            root.browse.runSearch("");
            root.detail = "";
        } else {
            root.browse.back();
            root.detail = "";
        }
        root.listRevision++;
    }
    // The Android BACK key (from the main window): one step back; at the top the app goes to
    // the background and keeps playing (Android), elsewhere the question whether to close it.
    function backPressed() {
        if (prepKeys.opened) {
            return;
        } else if (cdjExport.opened || sourceDialog.opened || convertDialog.opened) {
            // They close themselves when nothing is running.
            return;
        } else if (folderDialog.opened || quitDialog.opened || sourceMenu.opened || syncDialog.opened || settingsDialog.opened) {
            syncDialog.close();
            settingsDialog.close();
            folderDialog.close();
            quitDialog.close();
            sourceMenu.close();
        } else if (sortMenu.opened) {
            sortMenu.close();
        } else if (playlistCompare.opened) {
            if (!playlistCompare.back())
                playlistCompare.close();
        } else if (checkMenu.opened || checkDetails.opened || removeDialog.opened || trackMenu.opened || infoDialog.opened) {
            checkMenu.close();
            checkDetails.close();
            removeDialog.close();
            trackMenu.close();
            infoDialog.close();
        } else if (loadDialog.opened) {
            loadDialog.close();
        } else if (root.prep && prepDeck.popupOpened) {
            prepDeck.closePopup();
        } else if (root.prepPhoneDeck) {
            // PREPARATION on the phone: from the deck back to the library.
            root.prepDeckShown = false;
        } else if (root.checkTab && !root.nowPlayingOpen) {
            // The library check: back to the library.
            root.selectTab("tracks");
        } else if (root.nowPlayingOpen && nowPlaying.infoOpen) {
            nowPlaying.infoOpen = false;
        } else if (root.nowPlayingOpen) {
            root.nowPlayingOpen = false;
        } else if (root.selecting) {
            root.clearSelection();
        } else if (root.reorderMode) {
            root.endReorder();
        } else if (root.canGoBack) {
            root.goBack();
        } else if (Qt.platform.os === "android") {
            Mixxx.DeviceStatus.moveToBackground();
        } else {
            quitDialog.open();
        }
    }
    function openSearch() {
        if (root.pcSource) {
            root.searchOpen = true;
            root.pcSearch = "";
            searchField.text = "";
            searchField.forceActiveFocus();
            root.listRevision++;
            return;
        }
        root.ensureSource();
        root.showAllTracks();
        root.searchOpen = true;
        root.lib.mode = "SEARCH";
        searchField.text = "";
        searchField.forceActiveFocus();
    }
    function clearSearch() {
        // (The word being typed is not part of the text yet.)
        Qt.inputMethod.reset();
        searchField.clear();
        searchField.forceActiveFocus();
        Qt.inputMethod.show();
    }
    // A song was chosen or the list is scrolled: the keyboard of the phone goes away, the
    // search stays.
    function closeKeyboard() {
        if (!root.searchOpen || !searchField.activeFocus)
            return;
        Qt.inputMethod.commit();
        searchField.focus = false;
        Qt.inputMethod.hide();
    }
    function closeSearch() {
        root.searchOpen = false;
        searchField.focus = false;
        Qt.inputMethod.hide();
        root.selectTab(root.tab);
    }
    function headerTitle() {
        if (root.searchOpen)
            return "Search";
        if (root.detail !== "")
            return root.detail;
        if (root.pcSource && root.tab === "playlists" && root.pcStack.length > 0)
            return root.pcStack[root.pcStack.length - 1].name;
        if (!root.pcSource && root.tab === "playlists" && root.browse && root.browse.treeStack.length > 0)
            return root.browse.treeStack[root.browse.treeStack.length - 1].label;
        return "Library";
    }

    onVisibleChanged: {
        if (!visible)
            return;
        if (root.pcSource)
            root.listRevision++;
        else
            Qt.callLater(() => root.selectTab(root.tab));
    }
    // ---- the lists keep their place when their content is built anew ----
    // Which list is on the screen.
    function placeKey() {
        return [root.tab, root.pcSource, root.pcPlaylist, root.pcValue, root.detail, root.searchOpen ? "?" + root.pcSearch : "",
            root.sortState, root.pcStack.map(n => n.id || n.name).join("/")].join("\n");
    }
    function setRows(view, rows, keep) {
        const y = view.contentY - view.originY;
        view.model = rows;
        if (keep)
            root.scrollTo(view, y);
    }
    // y: from the top of the list.
    function scrollTo(view, y) {
        view.forceLayout();
        const end = Math.max(0, view.contentHeight + view.bottomMargin - view.height);
        view.contentY = view.originY + Math.max(-view.topMargin, Math.min(y, end));
    }
    Connections {
        // A reset puts the list at its top: the same tracks keep their place.
        property real keptY: 0
        property string keptKey: ""

        function keyOfRows() {
            const n = root.tracklist ? root.tracklist.rowCount() : 0;
            return n === 0 ? "" : [n, root.tracklist.getUrl(0), root.tracklist.getUrl(n - 1)].join("\n");
        }
        function onLayoutChanged() { root.listRevision++; }
        function onModelAboutToBeReset() {
            keptKey = trackView.visible ? keyOfRows() : "";
            keptY = trackView.contentY - trackView.originY;
        }
        function onModelReset() {
            root.listRevision++;
            const y = keptY;
            if (keptKey !== "" && keptKey === keyOfRows())
                Qt.callLater(() => root.scrollTo(trackView, y));
        }

        target: root.tracklist
        ignoreUnknownSignals: true
    }
    Connections {
        function onValuesChanged() { root.listRevision++; }
        function onTreeItemsChanged() { root.listRevision++; }

        target: root.browse
        ignoreUnknownSignals: true
    }
    // A new sync or a new search for the files on this device: the PC lists again.
    Connections {
        function onLibraryChanged() { root.listRevision++; }

        target: Mixxx.PcSync
    }

    // ================= playback =================
    // The deck that plays: deck 1; PREPARATION with 2 DECKS: the chosen one.
    property string activeGroup: "[Channel1]"
    readonly property var deck: Mixxx.PlayerManager.getPlayer(root.activeGroup)
    Mixxx.ControlProxy { id: playProxy; group: root.activeGroup; key: "play" }
    Mixxx.ControlProxy { id: durationProxy; group: root.activeGroup; key: "duration" }
    Mixxx.ControlProxy { id: bpmProxy; group: root.activeGroup; key: "file_bpm" }
    Mixxx.ControlProxy {
        id: positionProxy

        group: root.activeGroup
        key: "playposition"

        onValueChanged: {
            root.noteHeard();
            root.checkMediaJump();
            // End of the track: the next one (or the same again with REPEAT). Not in the DJ view:
            // with REPEAT the track of the player came onto deck 1 there when its track ended.
            if (root.active && !root.prep && value >= 0.998 && root.current && !root.endHandled) {
                root.endHandled = true;
                Qt.callLater(() => root.repeat ? root.playIndex(root.queueIndex) : root.next(true));
            } else if (value < 0.99) {
                root.endHandled = false;
            }
        }
    }
    readonly property bool playing: playProxy.value > 0
    // Phone: at which level each track plays (reports "suddenly quieter").
    Mixxx.ControlProxy { id: logGain; group: root.activeGroup; key: "replaygain" }
    Mixxx.ControlProxy { id: logPeak; group: root.activeGroup; key: "replaygain_peak" }
    Mixxx.ControlProxy { id: logTrim; group: root.activeGroup; key: "pregain" }
    Mixxx.ControlProxy { id: logVolume; group: root.activeGroup; key: "volume" }
    Mixxx.ControlProxy { id: logMaster; group: "[Master]"; key: "gain" }
    Mixxx.ControlProxy { id: logLimiter; group: "[Master]"; key: "limiter_reduction_db" }
    Mixxx.ControlProxy { id: logPlayerLevel; group: "[ReplayGain]"; key: "PlayerLevel" }
    Mixxx.ControlProxy { id: logAutoGain; group: "[ReplayGain]"; key: "ReplayGainEnabled" }
    Timer {
        interval: 15000
        running: !root.desktop && root.active && root.playing && root.currentLogUrl !== ""
        onTriggered: console.warn("FLXXX3 level:", root.current ? root.current.title : "", "| auto gain", logAutoGain.value,
            "player", logPlayerLevel.value, "gain", logGain.value.toFixed(3), "peak", logPeak.value.toFixed(3),
            "trim", logTrim.value.toFixed(2), "volume", logVolume.value.toFixed(2), "master", logMaster.value.toFixed(2),
            "limiter dB", logLimiter.value.toFixed(1))
    }
    readonly property string currentLogUrl: root.current ? String(root.current.url || "") : ""

    // ---- the system player (Android): note in the status bar, small player in the pulled
    // down notifications, keeps the app alive in the background ----
    property real mediaPos: 0
    property real mediaTime: 0
    function updateMedia() {
        if (!root.active || !root.current)
            return;
        const duration = durationProxy.value;
        root.mediaPos = positionProxy.value * duration;
        root.mediaTime = Date.now();
        Mixxx.DeviceStatus.updateMediaPlayer(root.fieldOf(root.current, "title"), root.fieldOf(root.current, "artist"),
            duration, root.mediaPos, root.playing);
    }
    // The system moves its position on by itself while playing; a jump (seek, next track) is
    // told to it.
    function checkMediaJump() {
        if (!root.active || !root.current || mediaUpdate.running)
            return;
        const pos = positionProxy.value * durationProxy.value;
        const expected = root.mediaPos + (root.playing ? (Date.now() - root.mediaTime) / 1000 : 0);
        if (Math.abs(pos - expected) > 2)
            mediaUpdate.restart();
    }
    onPlayingChanged: mediaUpdate.restart()
    onCurrentChanged: mediaUpdate.restart()
    Timer {
        id: mediaUpdate

        interval: 200
        onTriggered: root.updateMedia()
    }
    Connections {
        function onMediaCommand(command, positionMs) {
            // Android Auto asks for a list (also in the DJ view: it gets a note).
            if (command.startsWith("browse\n")) {
                Mixxx.DeviceStatus.mediaBrowseReply(positionMs, JSON.stringify(root.carBrowse(command.slice(7))));
                return;
            }
            if (!root.active)
                return;
            if (command.startsWith("playid\n")) {
                root.carPlay(command.slice(7));
                return;
            }
            if (command === "shuffle" || command === "repeat") {
                if (!root.prep) {
                    if (command === "shuffle")
                        root.shuffle = !root.shuffle;
                    else
                        root.repeat = !root.repeat;
                }
                return;
            }
            // DUAL: both decks stop (a call, the headphones pulled out).
            if (root.prepDual && (command === "pause" || (command === "toggle" && prepDeck.anyPlaying)))
                prepDeck.pauseBoth();
            else if (command === "play" && root.current)
                playProxy.value = 1;
            else if (command === "pause")
                playProxy.value = 0;
            else if (command === "toggle")
                root.togglePlay();
            else if (command === "next")
                root.next(false);
            else if (command === "previous")
                root.previous();
            else if (command === "seek" && durationProxy.value > 0)
                positionProxy.value = Math.max(0, Math.min(1, positionMs / 1000 / durationProxy.value));
            mediaUpdate.restart();
        }
        target: Mixxx.DeviceStatus
    }
    Connections {
        function onValueChanged() {
            mediaUpdate.restart();
        }
        target: durationProxy
    }

    // ---- Android Auto: the lists of the car (FlxBrowserService.java) ----
    // Entries: { id, t (title), s (line below), b: opens a list, p: plays }. Ids: "root", "pl"
    // and "pl/<folder>" (playlists), "list/<playlist>", "all" and "all/<letter>", "queue",
    // "hist"; tracks "t\n<list>\n<url>", "s\n<list>" (shuffle the list), "q\n<queue index>".
    function carNote(title, below) {
        return [{ id: "note", t: title, s: below || "" }];
    }
    function carLetter(t) {
        const c = String(t.artist || t.title || "").trim().charAt(0).toUpperCase();
        return c >= "A" && c <= "Z" ? c : "#";
    }
    function carAll() {
        return root.pcAll.filter(t => t.url !== "").sort((a, b) => (a.artist + a.title).localeCompare(b.artist + b.title));
    }
    // The playable tracks of a list of the car.
    function carTracks(list) {
        if (list.startsWith("list/"))
            return Mixxx.PcSync.playlistTracks("id:" + list.slice(5)).filter(t => t.url !== "");
        if (list.startsWith("all/"))
            return root.carAll().filter(t => root.carLetter(t) === list.slice(4));
        if (list === "hist")
            return Mixxx.TrackNotes.history().filter(t => t.url !== "");
        return [];
    }
    function carTrackItems(list) {
        return root.carTracks(list).map(t => ({ id: "t\n" + list + "\n" + t.url, t: root.fieldOf(t, "title") || t.title || "?", s: String(root.fieldOf(t, "artist") || t.artist || "").trim(), p: true }));
    }
    function carBrowse(parent) {
        if (!root.active)
            return root.carNote("FLXXX3 shows the DJ view", "switch to PLAYER on the phone");
        if (root.prep)
            return root.carNote("FLXXX3 is in PREPARATION", "switch to PLAYER on the phone");
        const library = root.pcSource;
        if (parent === "root") {
            return [
                { id: "pl", t: "Playlists", s: library ? Mixxx.PcSync.playlistList().filter(l => !l.folder).length + " playlists" : "", b: true },
                { id: "all", t: "All Tracks", s: library ? root.pcAll.filter(t => t.url !== "").length + " tracks" : "", b: true },
                { id: "queue", t: "Queue", s: root.queueShown.length > 0 ? root.queueShown.length + " next" : "", b: true },
                { id: "hist", t: "History", b: true }
            ];
        }
        if (parent === "queue") {
            if (!root.current)
                return root.carNote("Nothing in the queue");
            const out = [{ id: "q\n" + root.queueIndex, t: root.fieldOf(root.current, "title"), s: "now · " + root.fieldOf(root.current, "artist"), p: true }];
            root.queueShown.forEach((e, i) => out.push({ id: "q\n" + (root.queueStart + i), t: root.fieldOf(e.info, "title") || e.info.title, s: root.fieldOf(e.info, "artist") || e.info.artist || "", p: true }));
            return out;
        }
        if (parent === "hist") {
            const items = root.carTrackItems("hist");
            return items.length > 0 ? items : root.carNote("Nothing heard yet");
        }
        if (!library)
            return root.carNote("Choose the library as source", "on the phone (SOURCE)");
        if (parent === "all") {
            const counts = {};
            for (const t of root.carAll())
                counts[root.carLetter(t)] = (counts[root.carLetter(t)] || 0) + 1;
            return Object.keys(counts).sort().map(c => ({ id: "all/" + c, t: c, s: counts[c] + " tracks", b: true }));
        }
        if (parent.startsWith("all/"))
            return root.carTrackItems(parent);
        if (parent === "pl" || parent.startsWith("pl/")) {
            let nodes = Mixxx.PcSync.playlistTree();
            if (parent !== "pl") {
                const find = list => {
                    for (const n of list) {
                        if (n.id === parent.slice(3))
                            return n;
                        const inside = n.folder ? find(n.children || []) : null;
                        if (inside)
                            return inside;
                    }
                    return null;
                };
                const folder = find(nodes);
                nodes = folder ? folder.children || [] : [];
            }
            return nodes.filter(n => !!n.id).map(n => n.folder
                ? { id: "pl/" + n.id, t: n.name, s: (n.children || []).length + " entries", b: true }
                : { id: "list/" + n.id, t: n.name, s: (n.count || 0) + " tracks", b: true });
        }
        if (parent.startsWith("list/")) {
            const items = root.carTrackItems(parent);
            if (items.length === 0)
                return root.carNote("No track of this playlist is on the phone");
            return [{ id: "s\n" + parent, t: "Shuffle", s: items.length + " tracks", p: true }].concat(items);
        }
        return [];
    }
    function carPlay(id) {
        if (root.prep)
            return;
        const parts = id.split("\n");
        if (parts[0] === "q") {
            root.jumpTo(Number(parts[1]));
            return;
        }
        if (parts[0] !== "t" && parts[0] !== "s")
            return;
        const tracks = root.carTracks(parts[1]);
        let start = parts[0] === "t" ? tracks.findIndex(t => t.url === parts.slice(2).join("\n")) : Math.floor(Math.random() * tracks.length);
        if (start < 0 || tracks.length === 0)
            return;
        if (parts[0] === "s")
            root.shuffle = true;
        root.setList(tracks.map(t => ({ url: t.url, info: t, row: -1 })), start);
        root.startedUrl = tracks[start].url;
        root.pcOrigin = null;
        root.playIndex(start);
    }
    // The car is told when a list changes ("" = all of them).
    property var carChanged: ({})
    function carTell(list) {
        const c = Object.assign({}, root.carChanged);
        c[list] = true;
        root.carChanged = c;
        carTimer.restart();
    }
    Timer {
        id: carTimer

        interval: 500
        onTriggered: {
            const lists = root.carChanged[""] ? [""] : Object.keys(root.carChanged);
            root.carChanged = {};
            for (const list of lists)
                Mixxx.DeviceStatus.mediaListsChanged(list);
        }
    }
    onQueueIndexChanged: root.carTell("queue")
    onPcSourceChanged: root.carTell("")
    onShuffleChanged: Mixxx.DeviceStatus.setMediaModes(root.shuffle, root.repeat)
    onRepeatChanged: Mixxx.DeviceStatus.setMediaModes(root.shuffle, root.repeat)
    Connections {
        function onHistoryChanged() { root.carTell("hist"); }

        target: Mixxx.TrackNotes
    }
    Connections {
        function onLibraryChanged() { root.carTell(""); }

        target: Mixxx.PcSync
    }

    // ---- the player and the DJ view are kept apart ----
    // To the DJ view: the player stops, remembers where it was and all decks are emptied (the
    // DJ view starts with empty decks). Back in the player: the decks are emptied again and the
    // last track of the player is loaded at the place where it was (paused).
    readonly property bool active: AdvSettings.playerMode
    property real resumePosition: -1
    property real pendingSeek: -1
    Mixxx.ControlProxy { id: play1; group: "[Channel1]"; key: "play" }
    Mixxx.ControlProxy { id: play2; group: "[Channel2]"; key: "play" }
    Mixxx.ControlProxy { id: play3; group: "[Channel3]"; key: "play" }
    Mixxx.ControlProxy { id: play4; group: "[Channel4]"; key: "play" }
    Mixxx.ControlProxy { id: eject1; group: "[Channel1]"; key: "eject" }
    Mixxx.ControlProxy { id: eject2; group: "[Channel2]"; key: "eject" }
    Mixxx.ControlProxy { id: eject3; group: "[Channel3]"; key: "eject" }
    Mixxx.ControlProxy { id: eject4; group: "[Channel4]"; key: "eject" }
    Mixxx.ControlProxy { id: loaded1; group: "[Channel1]"; key: "track_loaded" }
    Mixxx.ControlProxy { id: loaded2; group: "[Channel2]"; key: "track_loaded" }
    Mixxx.ControlProxy { id: loaded3; group: "[Channel3]"; key: "track_loaded" }
    Mixxx.ControlProxy { id: loaded4; group: "[Channel4]"; key: "track_loaded" }
    // Only decks with a track: EJECT on an empty deck loads the track ejected last again (it
    // put the player's track on deck 2).
    function emptyDecks() {
        const decks = [[play1, eject1, loaded1], [play2, eject2, loaded2], [play3, eject3, loaded3], [play4, eject4, loaded4]];
        for (const [play, eject, loaded] of decks) {
            if (loaded.value <= 0)
                continue;
            play.value = 0;
            eject.value = 1;
            eject.value = 0;
        }
    }
    // A track of the player that was still loading when the mode was changed came onto the empty
    // deck afterwards and played in the DJ view. Looked for a moment longer (more than 500 ms
    // apart: a second EJECT within that time loads the track again).
    property string leftUrl: ""
    Timer {
        id: leftTimer

        property int tries: 0

        interval: 700
        repeat: true
        onTriggered: {
            if (root.active || --tries < 0) {
                stop();
                return;
            }
            const plain = url => { try { return decodeURIComponent(String(url)); } catch (e) { return String(url); } };
            // (Deck 2: PREPARATION with DUAL.)
            for (const [group, play, eject, loaded] of [["[Channel1]", play1, eject1, loaded1], ["[Channel2]", play2, eject2, loaded2]]) {
                const track = Mixxx.PlayerManager.getPlayer(group).currentTrack;
                if (loaded.value > 0 && track && plain(track.trackLocationUrl) === plain(root.leftUrl)) {
                    console.warn("FLXXX3 player: track came after the change to the DJ view, ejected");
                    play.value = 0;
                    eject.value = 1;
                    eject.value = 0;
                }
            }
        }
    }
    onActiveChanged: {
        root.carTell("");
        leftTimer.stop();
        if (!root.active) {
            root.leftUrl = root.current ? String(root.queue[root.queueIndex].url) : "";
            if (root.leftUrl !== "") {
                leftTimer.tries = 4;
                leftTimer.start();
            }
            Mixxx.DeviceStatus.stopMediaPlayer();
            root.nowPlayingOpen = false;
            root.resumePosition = root.current ? positionProxy.value : -1;
            root.emptyDecks();
            root.activeGroup = "[Channel1]";
        } else {
            root.emptyDecks();
            if (root.current && root.resumePosition >= 0) {
                root.pendingSeek = root.resumePosition;
                Qt.callLater(() => root.deck.loadTrackFromLocationUrl(root.queue[root.queueIndex].url, false));
            }
        }
    }
    Mixxx.ControlProxy {
        group: root.activeGroup
        key: "track_loaded"

        onValueChanged: {
            if (value > 0 && root.pendingSeek >= 0) {
                positionProxy.value = root.pendingSeek;
                root.pendingSeek = -1;
            }
        }
    }
    property bool endHandled: false
    property bool shuffle: false
    property bool repeat: false
    // The list a track was started from: [{ url, info, row }]; NEXT / PREVIOUS go through it.
    property var queue: []
    property int queueIndex: -1
    readonly property var current: queueIndex >= 0 && queueIndex < queue.length ? queue[queueIndex].info : null
    // The last track of the queue has played to the end: the queue shows nothing any more
    // (the track stays in the player).
    property bool queueDone: false
    // What the user put in and what has not played yet: only this is shown as the queue. The
    // other entries of `queue` are the list the track was started from.
    readonly property int queueStart: queueIndex + 1
    readonly property var queueShown: queueDone || queueIndex < 0 ? [] : queue.slice(queueStart, queueStart + queuedAhead)
    property bool nowPlayingOpen: false
    onPrepChanged: {
        root.carTell("");
        root.stopPreview();
        root.clearSelection();
        root.endTagMode();
        if (root.prep) {
            root.nowPlayingOpen = false;
            playProxy.value = 0;
        } else {
            // Out of PREPARATION (2 DECKS): only the deck of the player goes on playing.
            if (root.activeGroup !== "[Channel1]")
                play1.value = 0;
            if (root.activeGroup !== "[Channel2]")
                play2.value = 0;
        }
    }

    // PREPARATION with DUAL: the deck the track would go to plays: asks first.
    readonly property bool prepDual: root.prep && prepDeck.dualActive
    property bool loadConfirmed: false
    function askBeforeLoad(load) {
        if (root.loadConfirmed || !root.prepDual || !(playProxy.value > 0))
            return false;
        loadDialog.ask(load);
        return true;
    }

    // A track of the search while a list plays: it plays now, then the list it was goes on (also
    // with SHUFFLE). Before, the found tracks took the place of the playlist.
    function playFound(info, url, row) {
        if (!root.searchOpen || root.prep || root.queueIndex < 0 || root.queue.length < 2 || root.queueDone)
            return false;
        const q = root.queue.slice();
        q.splice(root.queueIndex + 1, 0, { url: url, info: Object.assign({}, info, { url: url }), row: row, queued: true });
        root.queue = q;
        root.startedUrl = url;
        if (!root.desktop)
            root.nowPlayingOpen = true;
        root.playIndex(root.queueIndex + 1);
        return true;
    }
    function playRow(row) {
        if (!root.tracklist)
            return;
        root.closeKeyboard();
        if (root.askBeforeLoad(() => root.playRow(row)))
            return;
        // The song screen opens at once and the track loads first; the queue of the
        // whole list is built right after (it takes a moment with long lists).
        const firstInfo = root.tracklist.rowInfo(row);
        firstInfo.url = String(root.tracklist.getUrl(row));
        if (root.playFound(firstInfo, firstInfo.url, row))
            return;
        root.startedUrl = firstInfo.url;
        root.setList([{ url: firstInfo.url, info: firstInfo, row: row }], 0);
        // Computer: the track shows in the bar, the library stays.
        if (!root.desktop)
            root.nowPlayingOpen = true;
        root.playIndex(0);
        Qt.callLater(root.buildQueue, row, firstInfo.url);
    }
    // Source PC: the queue is the open list without the tracks that are not on this device.
    // newList: this list from now on, also in the search (the SHUFFLE button above the tracks).
    function playPc(index, newList) {
        // (Before the keyboard goes: that can still change the word and with it the list.)
        const chosen = root.simpleList[index];
        root.closeKeyboard();
        if (root.askBeforeLoad(() => root.playPc(index, newList)))
            return;
        if (!newList && chosen && chosen.url && root.playFound(chosen, chosen.url, -1))
            return;
        const list = [];
        let start = -1;
        root.simpleList.forEach((t, i) => {
            if (t.url === "")
                return;
            if (i === index)
                start = list.length;
            list.push({ url: t.url, info: t, row: -1 });
        });
        if (start < 0)
            return;
        root.setList(list, start);
        root.startedUrl = list[start].url;
        // Where the track was started: swiping the song screen down goes back there.
        root.pcOrigin = root.searchOpen ? null : {
            tab: root.tab, stack: root.pcStack, playlist: root.pcPlaylist, value: root.pcValue,
            detail: root.detail
        };
        if (!root.desktop)
            root.nowPlayingOpen = true;
        root.playIndex(start);
    }
    property var pcOrigin: null
    property string startedUrl: ""
    // Computer: the song screen is open over the whole library (the library is hidden then,
    // the see-through song screen would show it).
    readonly property bool libraryCovered: root.desktop && root.nowPlayingOpen && nowPlaying.y <= 0
    function openUtility() {
        settingsDialog.open();
    }
    // Something covers the library (a dialog, a menu, the song screen): nothing below may react
    // to a click, tap, long press or the wheel. Every new popup belongs in popupOpen.
    readonly property bool popupOpen: sourceMenu.opened || sortMenu.opened || trackMenu.opened || playlistActions.opened || checkMenu.opened
        || nameDialog.opened || deleteDialog.opened || playlistPicker.opened || quitDialog.opened || loadDialog.opened
        || folderDialog.opened || syncDialog.opened || settingsDialog.opened || cdjExport.opened || sourceDialog.opened || convertDialog.opened
        || sectionMenu.opened || reviewDialog.opened || infoDialog.opened || removeDialog.opened || againDialog.opened || rbDeleteDialog.opened || folderSort.opened || playlistCompare.opened || prepKeys.opened
        || (root.prep && prepDeck.popupOpened)
    readonly property bool libraryBlocked: root.libraryCovered || root.popupOpen || root.prepPhoneDeck
        || (root.nowPlayingOpen && nowPlaying.y <= 0)
    // Computer: ESC closes the song screen.
    Shortcut {
        enabled: root.desktop && root.nowPlayingOpen && !root.popupOpen
        sequence: "Esc"
        onActivated: root.nowPlayingOpen = false
    }
    Timer {
        id: prepareNext

        interval: 4000
        onTriggered: {
            const next = root.queueIndex + 1;
            if (next > 0 && next < root.queue.length && root.queue[next].url) {
                Mixxx.TrackNotes.sketch(root.queue[next].url, 200);
                if (root.active && AdvSettings.values.autoGainPlayer !== 0)
                    Mixxx.Analysis.measureAhead(String(root.queue[next].url));
            }
        }
    }
    // Back from the song screen: the list the track was started from, at the track.
    function returnToOrigin() {
        const o = root.pcOrigin;
        let moved = false;
        if (root.pcSource && o && !root.searchOpen) {
            if (root.tab !== o.tab || root.pcStack !== o.stack || root.pcPlaylist !== o.playlist
                    || root.pcValue !== o.value) {
                root.tab = o.tab;
                root.pcStack = o.stack;
                root.pcPlaylist = o.playlist;
                root.pcValue = o.value;
                root.detail = o.detail;
                root.listRevision++;
                moved = true;
            }
        }
        const url = root.current ? root.current.url : "";
        // Still the song that was tapped (or PREPARATION): the list stays where it is.
        if (!url || (!moved && (root.prep || url === root.startedUrl)))
            return;
        if (root.pcSource || root.historyTab) {
            const i = root.simpleList.findIndex(t => t.url === url);
            if (i >= 0)
                pcTrackView.positionViewAtIndex(i, ListView.Contain);
        } else if (root.tracklist && trackView.visible) {
            const n = Math.min(root.tracklist.rowCount(), 3000);
            for (let r = 0; r < n; ++r) {
                if (String(root.tracklist.getUrl(r)) === url) {
                    trackView.positionViewAtIndex(r, ListView.Contain);
                    break;
                }
            }
        }
    }
    onNowPlayingOpenChanged: {
        // PREPARATION: the deck above the library instead of the song screen (phone: the
        // deck over the whole screen).
        if (root.prep && root.nowPlayingOpen) {
            if (!root.desktop)
                root.prepDeckShown = true;
            root.nowPlayingOpen = false;
            return;
        }
        if (!root.nowPlayingOpen)
            Qt.callLater(root.returnToOrigin);
    }
    function buildQueue(row, url) {
        // The user may have picked another song meanwhile.
        if (!root.tracklist || root.queueIndex !== 0 || root.queue.length !== 1 + root.queuedAhead || root.queue[0].url !== url)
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
        root.setList(list, start);
        root.queueIndex = start;
    }
    // play: also in PREPARATION (it only loads there).
    function playIndex(i, noPlay, play) {
        if (i < 0 || i >= root.queue.length)
            return;
        if (root.askBeforeLoad(() => root.playIndex(i, noPlay, play)))
            return;
        const entry = root.queue[i];
        if (!root.prep)
            root.notePlayed(entry);
        // Rekordbox data (waveform, beat grid, cues) is read when the model gives the track.
        if (root.tracklist && entry.row >= 0 && entry.row < root.tracklist.rowCount() && String(root.tracklist.getUrl(entry.row)) === entry.url && root.tracklist.getTrack)
            root.tracklist.getTrack(entry.row);
        root.queueIndex = i;
        root.queueDone = false;
        root.endHandled = false;
        root.historyAdded = false;
        // The waveform sketch of the next track is made in the background a little later:
        // it is then there at once.
        prepareNext.restart();
        playProxy.value = 0;
        root.deck.loadTrackFromLocationUrl(entry.url, play || (!root.prep && !noPlay));
    }
    // Tracks put in with "Play next" / "Add to queue": they come right after the current one,
    // in this order, also with SHUFFLE, and stay when a track of another list is started.
    property int queuedAhead: 0
    function setList(list, start) {
        const waiting = root.queueShown;
        const q = list.slice();
        q.splice(start + 1, 0, ...waiting);
        root.queue = q;
        root.queuedAhead = waiting.length;
    }
    // To another track of the list: the queue goes along (it comes after that one).
    function jumpTo(i) {
        if (i < 0 || i >= root.queue.length || root.askBeforeLoad(() => root.jumpTo(i)))
            return;
        const waiting = root.queueShown;
        const entry = root.queue[i];
        if (waiting.length > 0 && waiting.indexOf(entry) < 0) {
            const now = root.queue[root.queueIndex];
            const q = root.queue.slice();
            q.splice(root.queueStart, waiting.length);
            q.splice(q.indexOf(entry) + 1, 0, ...waiting);
            root.queue = q;
            root.queueIndex = q.indexOf(now);
            i = q.indexOf(entry);
        }
        root.playIndex(i);
    }
    // A track of the queue is tapped: it plays now, the others go on waiting.
    function playQueued(i) {
        if (i < root.queueStart || i >= root.queueStart + root.queuedAhead || root.askBeforeLoad(() => root.playQueued(i)))
            return;
        const q = root.queue.slice();
        q.splice(root.queueStart, 0, q.splice(i, 1)[0]);
        root.queue = q;
        root.queuedAhead--;
        root.playIndex(root.queueStart);
    }

    // ---- SHUFFLE ----
    // What was started since the program runs, the newest at the end (also what was skipped).
    property var played: []
    function notePlayed(entry) {
        const last = root.played[root.played.length - 1];
        if (!last || last.url !== entry.url)
            root.played = root.played.slice(-499).concat([entry]);
    }
    // One at random. The tracks that played last (here and in the history) do not come: at
    // least seven out of ten others of the list play before a track comes again.
    function pickRandom(list, skip) {
        const pool = [];
        for (let i = 0; i < list.length; ++i) {
            if (i !== skip && list[i].url && !list[i].queued)
                pool.push(i);
        }
        if (pool.length === 0)
            return -1;
        const age = {};
        let n = 0;
        for (const e of root.played.slice().reverse().concat(Mixxx.TrackNotes.history())) {
            if (e.url && age[e.url] === undefined)
                age[e.url] = n++;
        }
        const known = pool.filter(i => age[list[i].url] !== undefined).sort((a, b) => age[list[a].url] - age[list[b].url]);
        const out = {};
        known.slice(0, Math.floor(pool.length * 0.7)).forEach(i => out[i] = true);
        const free = pool.filter(i => !out[i]);
        return free[Math.floor(Math.random() * free.length)];
    }
    // The button above the tracks: SHUFFLE on, and the list shown starts with one at random.
    function playShuffled() {
        const i = root.pickRandom(root.simpleList, -1);
        if (i < 0)
            return;
        root.shuffle = true;
        root.playPc(i, true);
    }
    function queueTrack(info, url, playNext) {
        if (!url)
            return;
        const entry = { url: url, info: Object.assign({}, info, { url: url }), row: -1, queued: true };
        if (root.queueIndex < 0 || root.queue.length === 0 || root.queueDone) {
            root.queue = [entry];
            root.queuedAhead = 0;
            root.playIndex(0);
            return;
        }
        const q = root.queue.slice();
        const at = root.queueIndex + 1 + (playNext ? 0 : root.queuedAhead);
        q.splice(at, 0, entry);
        root.queue = q;
        root.queuedAhead++;
    }
    function next(automatic) {
        // (The end of a track can come just after the change to the DJ view.)
        if (!root.active || root.queue.length === 0 || root.askBeforeLoad(() => root.next(automatic)))
            return;
        const random = root.shuffle && root.queuedAhead === 0 ? root.pickRandom(root.queue, root.queueIndex) : -1;
        if (root.queuedAhead > 0 && root.queueIndex + 1 < root.queue.length) {
            root.queuedAhead--;
            root.playIndex(root.queueIndex + 1);
        } else if (random >= 0) {
            root.playIndex(random);
        } else if (root.queueIndex + 1 < root.queue.length) {
            root.playIndex(root.queueIndex + 1);
        } else if (automatic) {
            playProxy.value = 0;
            root.queueDone = true;
        }
    }
    function previous() {
        // Like other players: more than 3 s in, back to the start of the track.
        // PREPARATION: to the first beat, where the track also waits after loading.
        const first = root.prep && durationProxy.value > 0 && root.deck.currentTrack ? root.deck.currentTrack.firstBeatSeconds() : 0;
        const start = first > 0 ? first / durationProxy.value : 0;
        if (positionProxy.value * durationProxy.value > 3) {
            positionProxy.value = start;
            return;
        }
        let before = root.queueIndex - 1;
        if (root.shuffle) {
            // SHUFFLE goes forward only: back is the track that played before this one. Found by
            // its file (the list is built anew after the start and when the library changes, so
            // the entries are other objects then); not in the list any more: it comes in again.
            const list = root.played.slice();
            const now = root.queue[root.queueIndex];
            while (list.length > 0 && (!list[list.length - 1].url || (now && list[list.length - 1].url === now.url)))
                list.pop();
            if (list.length > 0) {
                const last = list.pop();
                before = root.queue.findIndex(e => e.url === last.url);
                if (before < 0 && root.queueIndex >= 0) {
                    const q = root.queue.slice();
                    q.splice(root.queueIndex, 0, { url: last.url, info: last.info, row: -1 });
                    root.queue = q;
                    before = root.queueIndex;
                    root.queueIndex++;
                }
                if (!root.prepDual)
                    root.played = list;
            }
        }
        if (before >= 0)
            root.jumpTo(before);
        else
            positionProxy.value = start;
    }
    // Computer (Windows): music folders from the folder picker of Windows (several at once).
    function pickMusicFolders() {
        const picked = Mixxx.PcSync.pickFolders();
        if (picked.length === 0)
            return;
        folderDialog.selected = picked;
        folderDialog.addSelected();
    }
    // ---- computer: how many songs (shown after the entries of the sidebar) ----
    readonly property int allTrackCount: root.pcSource ? root.pcAll.filter(t => t.url !== "").length : 0
    readonly property int historyCount: {
        root.historyRevision;
        return root.desktop ? Mixxx.TrackNotes.history().length : 0;
    }
    function sideCount(id) {
        if (id === "tracks")
            return root.pcSource ? String(root.allTrackCount) : "";
        if (id === "queue")
            return root.queueShown.length > 0 ? String(root.queueShown.length) : "";
        if (id === "history")
            return root.historyCount > 0 ? String(root.historyCount) : "";
        return "";
    }
    // Songs in a music folder (the library of FLXXX3).
    function folderTrackCount(path) {
        const key = String(path).replace(/\\/g, "/").toLowerCase().replace(/\/$/, "") + "/";
        let n = 0;
        for (const t of root.pcAll) {
            if (t.url === "")
                continue;
            let p = decodeURIComponent(String(t.url).replace(/^file:\/\/\/?/, "")).toLowerCase();
            if (p.startsWith(key))
                n++;
        }
        return n;
    }

    // ---- computer: the check of the library ----
    // "missing" (rekordbox knows it, the file is gone), "outside" (outside the music folders),
    // "own" (in the music folders, not in rekordbox), "removed" (taken out of FLXXX3)
    property string checkKind: "missing"
    property var checkLists: ({ missing: [], outside: [], own: [], dupes: [], removed: [] })
    property int dupeGroups: 0
    function refreshCheck() {
        // Duplicates: a line per track, then a line per file of it.
        const groups = Mixxx.PcSync.duplicates();
        const dupes = [];
        groups.forEach(g => {
            dupes.push({ type: "group", title: g.title, artist: g.artist, count: g.files.length });
            g.files.forEach(f => dupes.push({ type: "file", path: f.path, size: f.size, rekordbox: f.rekordbox }));
        });
        root.dupeGroups = groups.length;
        root.checkSel = {};
        root.checkLists = {
            dupes: dupes,
            // Only files (not streaming tracks like "soundcloud:tracks:…").
            missing: Mixxx.PcSync.checkList("missing").filter(t => /^([A-Za-z]:[\\\/]|\\\\|\/)/.test(t.path)),
            outside: Mixxx.PcSync.checkList("outside"),
            own: Mixxx.PcSync.checkList("own"),
            removed: Mixxx.PcSync.checkList("removed")
        };
    }
    // The ticked rows of the check (key: the path, else the id).
    property var checkSel: ({})
    readonly property int checkSelCount: Object.keys(checkSel).length
    onCheckKindChanged: checkSel = {}
    function checkKey(t) {
        return t.path || t.id || "";
    }
    function checkToggle(t) {
        const k = root.checkKey(t);
        if (k === "" || t.type === "group")
            return;
        const o = Object.assign({}, root.checkSel);
        if (o[k])
            delete o[k];
        else
            o[k] = true;
        root.checkSel = o;
    }
    function checkSelectAll() {
        const o = {};
        (root.checkLists[root.checkKind] || []).forEach(t => {
            if (t.type !== "group" && root.checkKey(t) !== "")
                o[root.checkKey(t)] = true;
        });
        root.checkSel = o;
    }
    function checkSelected() {
        return (root.checkLists[root.checkKind] || []).filter(t => t.type !== "group" && root.checkSel[root.checkKey(t)]);
    }
    // Delete: missing tracks from rekordbox (or FLXXX3), files from FLXXX3 or the disk.
    function checkDelete(list) {
        if (!list || list.length === 0)
            return;
        if (root.checkKind === "missing")
            rbDeleteDialog.ask(list);
        else
            removeDialog.ask(list);
    }
    function checkPutBack(list) {
        if (!list || list.length === 0)
            return;
        Mixxx.PcSync.restoreFiles(list.map(t => t.path));
        root.refreshCheck();
    }
    function fileUrlOf(path) {
        // "%", "#" and "?" are part of the file name, not of the URL.
        const p = String(path || "").replace(/\\/g, "/").replace(/%/g, "%25").replace(/#/g, "%23").replace(/\?/g, "%3F");
        if (p === "")
            return "";
        return p.startsWith("//") ? "file:" + p : "file:///" + p.replace(/^\/+/, "");
    }
    // A track of the check as the player takes it (title, artist, url).
    function checkInfo(e) {
        const url = root.fileUrlOf(e.path);
        const file = String(e.path || "").substring(Math.max(String(e.path || "").lastIndexOf("\\"), String(e.path || "").lastIndexOf("/")) + 1);
        return { title: e.title || file, artist: e.artist || "", url: url };
    }
    // Play a track of the check (the queue: the playable tracks of the list from there on).
    function playCheck(t) {
        if (!t || t.type === "group" || root.checkKind === "missing")
            return;
        const list = [];
        let start = -1;
        // (The rows get copies of the entries: compared by path.)
        const key = root.checkKey(t);
        (root.checkLists[root.checkKind] || []).forEach(e => {
            if (e.type === "group" || !e.path)
                return;
            if (root.checkKey(e) === key)
                start = list.length;
            const info = root.checkInfo(e);
            list.push({ url: info.url, info: info, row: -1 });
        });
        if (start < 0)
            return;
        root.setList(list, start);
        root.playIndex(start);
    }
    function openCheck(kind) {
        if (kind)
            root.checkKind = kind;
        if (root.searchOpen)
            root.closeSearch();
        // The list must not open below the settings or (phone) the deck.
        settingsDialog.close();
        root.nowPlayingOpen = false;
        root.prepDeckShown = false;
        root.refreshCheck();
        root.selectTab("check");
    }
    Connections {
        function onLibraryChanged() {
            if (root.checkTab)
                root.refreshCheck();
        }

        target: Mixxx.PcSync
    }

    // ---- computer: drag a track from the library onto the player bar ----
    property string selectedUrl: ""
    // Computer: several tracks (Ctrl / Shift + click, Ctrl + A), file URLs.
    readonly property bool multiSelect: root.desktop
    property var selection: ({})
    readonly property int selectedCount: Object.keys(root.selection).length
    // Phone: holding a track chooses it, then a tap on others chooses them as well; what to do
    // with them is in the bar at the bottom (selectBar). The values are the tracks.
    readonly property bool selecting: !root.desktop && root.selectedCount > 0
    function toggleSelect(info, url) {
        if (String(url || "") === "")
            return;
        const chosen = Object.assign({}, root.selection);
        if (chosen[url])
            delete chosen[url];
        else
            chosen[url] = Object.assign({}, info, { url: url });
        root.selection = chosen;
    }
    // All the chosen ones, in the order of the list.
    function selectedTracks() {
        if (root.pcSource || root.historyTab)
            return root.simpleList.filter((t, i, list) => t.url !== "" && !!root.selection[t.url] && list.findIndex(x => x.url === t.url) === i);
        return Object.keys(root.selection).map(u => root.selection[u]);
    }
    function queueTracks(tracks, playNext) {
        let rest = tracks;
        // Nothing there yet: the first one starts to play.
        if (tracks.length > 1 && (root.queueIndex < 0 || root.queue.length === 0 || root.queueDone)) {
            root.queueTrack(tracks[0], tracks[0].url, false);
            rest = tracks.slice(1);
        }
        for (const t of playNext ? rest.slice().reverse() : rest)
            root.queueTrack(t, t.url, playNext);
    }
    // The free room below the lists.
    readonly property real bottomRoom: root.selecting ? selectBar.height + root.u
        : (miniPlayer.visible ? miniPlayer.height + root.u : root.u) + root.navInset
    // PREPARATION on the phone: the lists end above the Android keys (there is no mini player
    // below them), so the last song never lies under the keys.
    readonly property real listInset: root.prep && !root.desktop ? root.navInset : 0
    function selectRow(index, extend, keep) {
        const list = root.simpleList;
        if (!list[index] || list[index].url === "")
            return;
        const url = list[index].url;
        const from = extend ? list.findIndex(t => t.url === root.selectedUrl) : -1;
        const chosen = keep ? Object.assign({}, root.selection) : {};
        // The row clicked before (it was the only one) belongs to it.
        if (keep && root.selectedCount === 0 && root.selectedUrl !== "" && list.some(t => t.url === root.selectedUrl))
            chosen[root.selectedUrl] = true;
        if (from >= 0) {
            for (let i = Math.min(from, index); i <= Math.max(from, index); i++) {
                if (list[i].url !== "")
                    chosen[list[i].url] = true;
            }
            root.selection = chosen;
            return;
        }
        if (keep && chosen[url])
            delete chosen[url];
        else
            chosen[url] = true;
        root.selection = chosen;
        root.selectedUrl = url;
    }
    function selectAllRows() {
        const chosen = {};
        for (const t of root.simpleList) {
            if (t.url !== "")
                chosen[t.url] = root.desktop ? true : t;
        }
        root.selection = chosen;
    }
    function clearSelection() {
        if (root.selectedCount > 0)
            root.selection = {};
    }
    onMultiSelectChanged: root.clearSelection()
    // The tracks a menu or a drag is for: the chosen ones if this one belongs to them.
    function chosenTracks(info, url) {
        if (root.multiSelect && root.selection[url])
            return root.simpleList.filter(t => t.url !== "" && !!root.selection[t.url]);
        return [Object.assign({}, info, { url: url })];
    }
    // Their ids for the rekordbox playlists (each once; without those that cannot go into them).
    function playlistIdsOf(tracks) {
        const ids = tracks.map(t => root.rekordboxIdOf(t)).filter(id => id !== "");
        return Array.from(new Set(ids));
    }
    // The open playlist, when tracks can be taken out of it ("" for a folder, the history, ...).
    readonly property string editablePlaylist: {
        root.listRevision;
        if (!root.pcSource || !root.inPlaylist || root.pcPlaylist.indexOf("id:") !== 0 || !Mixxx.PcSync.playlistsEditable)
            return "";
        const id = root.pcPlaylist.slice(3);
        return Mixxx.PcSync.isPlaylist(id) ? id : "";
    }
    // Only out of the playlist: the files and the library stay as they are.
    function removeFromOpenPlaylist(tracks) {
        const id = root.editablePlaylist;
        const ids = root.playlistIdsOf(tracks);
        if (id === "" || ids.length === 0)
            return;
        // The track below the last one removed is the chosen one then.
        const gone = t => ids.indexOf(root.rekordboxIdOf(t)) >= 0;
        const list = root.pcTracks;
        let last = -1;
        for (let i = 0; i < list.length; i++) {
            if (gone(list[i]))
                last = i;
        }
        const next = list.find((t, i) => i > last && t.url !== "");
        root.clearSelection();
        root.selectedUrl = next ? next.url : "";
        // After the click has ended: the rows are built anew.
        Qt.callLater(() => Mixxx.PcSync.removeTracksFromPlaylist(id, ids));
    }
    Shortcut {
        enabled: root.desktop && root.editablePlaylist !== "" && root.visible && !root.libraryBlocked && !root.dragging
        sequence: "Delete"
        onActivated: {
            const list = root.simpleList;
            root.removeFromOpenPlaylist(root.selectedCount > 0 ? list.filter(t => t.url !== "" && !!root.selection[t.url])
                : list.filter(t => t.url !== "" && t.url === root.selectedUrl));
        }
    }
    // Another list: what cannot be seen is not selected.
    readonly property string listKey: root.pcSource + "|" + (root.desktop ? "" : root.detail) + "|" + root.tab + "|" + root.pcPlaylist + "|" + root.pcValue + "|" + (root.searchOpen ? root.pcSearch : "")
    onListKeyChanged: root.clearSelection()

    // ---- computer, PREPARATION: the analysis ----
    // The tracks of the library and of the open playlist neither rekordbox nor FLXXX3 analysed.
    readonly property var unanalysedUrls: {
        if (!root.desktop || !root.prep || !root.pcSource)
            return [];
        const urls = {};
        for (const t of root.pcAll.concat(root.pcTracks)) {
            if (t.unanalysed && t.url !== "")
                urls[t.url] = true;
        }
        return Object.keys(urls);
    }
    readonly property var selectedUnanalysed: root.unanalysedUrls.filter(u => !!root.selection[u])
    Shortcut {
        enabled: root.multiSelect && root.pcSource && root.visible && !root.popupOpen && !searchField.activeFocus
        sequence: "Ctrl+A"
        onActivated: root.selectAllRows()
    }
    Shortcut {
        enabled: root.multiSelect && root.selectedCount > 0 && root.visible && !root.popupOpen && !root.searchOpen
        sequence: "Esc"
        onActivated: root.clearSelection()
    }
    property bool dragging: false
    property bool dragOverBar: false
    property string dragLabel: ""
    property point dragPoint: Qt.point(0, 0)
    // Computer, in a playlist: a track dragged within the list gets another place (a line shows
    // where). Only in the playlist's own order, not sorted by a column.
    property string reorderId: ""
    property int reorderFrom: -1
    property int dropIndex: -1
    property int rowScroll: 0 // -1 up, 1 down, while dragging at the edge
    property point dragScene: Qt.point(0, 0)
    property string dragHint: ""
    function reorderBegin(index, info) {
        root.reorderId = "";
        root.dragHint = "";
        root.reorderFrom = index;
        if (!root.desktop || !root.pcSource || !root.inPlaylist || root.pcPlaylist.indexOf("id:") !== 0
                || !Mixxx.PcSync.playlistsEditable || !Mixxx.PcSync.isPlaylist(root.pcPlaylist.slice(3)))
            return;
        if (root.sortState !== "")
            root.dragHint = "Sorted by a column: click # to change the order";
        else if (String(info.id).startsWith("ph:"))
            root.dragHint = "Only on the phone: stays at the end";
        else
            root.reorderId = root.pcPlaylist.slice(3);
    }
    function reorderMove() {
        root.dropIndex = -1;
        root.rowScroll = 0;
        if (root.reorderId === "" || root.dragOverBar)
            return;
        const p = pcTrackView.mapFromItem(null, root.dragScene.x, root.dragScene.y);
        if (p.x < 0 || p.x > pcTrackView.width || p.y < 0 || p.y > pcTrackView.height)
            return;
        // Phone: the mini player lies over the end of the list.
        const bottom = pcTrackView.height - (root.desktop ? 0 : pcTrackView.bottomMargin);
        const edge = root.u * 2;
        root.rowScroll = p.y > bottom - edge ? 1 : (p.y < edge ? -1 : 0);
        const i = Math.round((p.y + pcTrackView.contentY - pcTrackView.originY) / root.tableRowHeight);
        const to = Math.max(0, Math.min(root.reorderEnd(), i));
        if (to !== root.reorderFrom && to !== root.reorderFrom + 1)
            root.dropIndex = to;
    }
    // Phone, PREPARATION: the strip with the waveform below the title (button above the list,
    // settings; not while tracks are moved).
    property bool showWaves: Mixxx.Config.androidSetting("player_show_waves", "1") === "1"
    readonly property bool wavesOn: !root.desktop && root.prep && root.showWaves
    readonly property bool waveStrip: root.wavesOn && !root.reorderMode
    function toggleWaves() {
        root.showWaves = !root.showWaves;
        root.saveSettings();
    }
    // The rows get another height: the first one on the screen stays there.
    onWavesOnChanged: {
        if (root.desktop || root.reorderMode)
            return;
        const view = root.pcSource || root.historyTab ? pcTrackView : trackView;
        const before = Math.round(root.lu * 3.4) + (root.wavesOn ? 0 : Math.round(root.lu * 1.65));
        const top = Math.round((view.contentY - view.originY) / before);
        if (top <= 0)
            return;
        Qt.callLater(() => {
            view.forceLayout();
            view.positionViewAtIndex(Math.min(top, view.count - 1), ListView.Beginning);
        });
    }
    readonly property real waveRoom: root.waveStrip ? Math.round(root.lu * 1.65) : 0
    readonly property real tableRowHeight: Math.round(root.lu * (root.desktop ? 2.4 : 3.4)) + root.waveRoom
    // The last place a track can go to: before the files only the phone has.
    function reorderEnd() {
        const list = root.reorderMode ? root.reorderList : root.pcTracks;
        let n = list.length;
        while (n > 0 && String(list[n - 1].id).startsWith("ph:"))
            n--;
        return n;
    }
    // What to move before what. Which one, if a track is in the playlist more than once.
    function moveOf(list, from, to) {
        const nth = i => list.slice(0, i).filter(t => t.id === list[i].id).length;
        return {
            track: String(list[from].id), nth: nth(from),
            before: to < list.length ? String(list[to].id) : "", beforeNth: to < list.length ? nth(to) : 0
        };
    }

    // ---- phone: the order of a playlist ("Reorder" above its tracks) ----
    // A mode of its own (holding a row is the menu of the track): every row has a handle, a tap
    // plays nothing. "Done" takes the new order over, "Cancel" and BACK forget it.
    property bool reorderMode: false
    property var reorderList: []
    property var reorderMoves: []
    readonly property bool canReorder: {
        root.listRevision;
        return !root.desktop && root.pcSource && root.inPlaylist && root.pcPlaylist.indexOf("id:") === 0
            && Mixxx.PcSync.playlistsEditable && Mixxx.PcSync.isPlaylist(root.pcPlaylist.slice(3));
    }
    function startReorder() {
        if (!root.canReorder || root.sortState !== "")
            return;
        root.clearSelection();
        // (In rows: they are lower without the waveforms.)
        const top = (pcTrackView.contentY - pcTrackView.originY) / root.tableRowHeight;
        root.reorderList = root.pcTracks.slice();
        root.reorderMoves = [];
        root.reorderMode = true;
        root.scrollTo(pcTrackView, top * root.tableRowHeight);
    }
    function endReorder() {
        if (!root.reorderMode)
            return;
        const top = (pcTrackView.contentY - pcTrackView.originY) / root.tableRowHeight;
        root.dragCancel();
        root.reorderMode = false;
        root.reorderList = [];
        root.reorderMoves = [];
        root.scrollTo(pcTrackView, top * root.tableRowHeight);
    }
    function finishReorder() {
        const id = root.pcPlaylist.slice(3);
        const moves = root.reorderMoves;
        const top = (pcTrackView.contentY - pcTrackView.originY) / root.tableRowHeight;
        root.endReorder();
        if (moves.length > 0)
            Mixxx.PcSync.moveTracksInPlaylist(id, moves);
        Qt.callLater(() => root.scrollTo(pcTrackView, top * root.tableRowHeight));
    }
    function handleBegin(index, label) {
        root.reorderFrom = index;
        root.reorderId = root.pcPlaylist.slice(3);
        root.dragBegin(label);
    }
    function handleMove(scenePoint) {
        root.dragPoint = root.mapFromItem(null, scenePoint.x, scenePoint.y);
        root.dragScene = scenePoint;
        root.reorderMove();
    }
    function handleEnd() {
        const from = root.reorderFrom;
        const to = root.dropIndex;
        root.dragging = false;
        root.reorderClear();
        if (to < 0 || from < 0 || from >= root.reorderList.length)
            return;
        // After the touch has ended: the rows are built anew.
        Qt.callLater(() => {
            if (!root.reorderMode)
                return;
            const list = root.reorderList.slice();
            root.reorderMoves = root.reorderMoves.concat([root.moveOf(list, from, to)]);
            const track = list.splice(from, 1)[0];
            list.splice(to > from ? to - 1 : to, 0, track);
            const y = pcTrackView.contentY;
            root.reorderList = list;
            pcTrackView.forceLayout();
            pcTrackView.contentY = y;
        });
    }
    Timer {
        interval: 30
        repeat: true
        running: root.dragging && root.rowScroll !== 0
        onTriggered: {
            const min = pcTrackView.originY;
            const max = Math.max(min, pcTrackView.originY + pcTrackView.contentHeight - pcTrackView.height + pcTrackView.bottomMargin);
            pcTrackView.contentY = Math.max(min, Math.min(max, pcTrackView.contentY + root.rowScroll * root.u * 0.5));
            root.reorderMove();
        }
    }
    function reorderDrop(tracks) {
        const list = root.pcTracks;
        const from = root.reorderFrom;
        const to = root.dropIndex;
        const id = root.reorderId;
        if (id === "" || to < 0 || from < 0 || from >= list.length)
            return;
        if (tracks.length > 1) {
            // Several: one after the other before the first track below that is not one of them.
            const known = t => !String(t.id).startsWith("ph:");
            const cur = list.slice();
            const moving = cur.filter(t => known(t) && tracks.indexOf(t) >= 0);
            const end = root.reorderEnd();
            let before = null;
            for (let i = to; i < end && !before; i++) {
                if (moving.indexOf(cur[i]) < 0)
                    before = cur[i];
            }
            const moves = [];
            for (const t of moving) {
                const a = cur.indexOf(t);
                const b = before ? cur.indexOf(before) : end;
                if (b === a || b === a + 1)
                    continue;
                moves.push(root.moveOf(cur, a, b));
                cur.splice(a, 1);
                cur.splice(b > a ? b - 1 : b, 0, t);
            }
            if (moves.length > 0)
                Qt.callLater(() => Mixxx.PcSync.moveTracksInPlaylist(id, moves));
            return;
        }
        const m = root.moveOf(list, from, to);
        // After the drag has ended: the list is built anew.
        Qt.callLater(() => Mixxx.PcSync.moveInPlaylist(id, m.track, m.nth, m.before, m.beforeNth));
    }
    function reorderClear() {
        root.reorderId = "";
        root.reorderFrom = -1;
        root.dropIndex = -1;
        root.rowScroll = 0;
        root.dragHint = "";
    }
    // The dragged row is gone (the list was built anew meanwhile).
    function dragCancel() {
        root.reorderClear();
        root.clearTrackDrop();
        root.dragTracks = [];
        root.dragging = false;
        root.dragOverBar = false;
        prepDeck.dropGroup = "";
    }
    function dragBegin(label, tracks) {
        root.dragTracks = tracks || [];
        root.dragLabel = root.dragTracks.length > 1 ? root.dragTracks.length + " tracks" : String(label || "");
        root.dragging = true;
    }
    // Computer: the dragged tracks (empty: only the one given to dragEnd) and the playlist of
    // the sidebar they are over.
    property var dragTracks: []
    property bool dragOverSide: false
    property string trackDropId: ""
    property string trackDropFolder: ""
    function clearTrackDrop() {
        root.trackDropId = "";
        root.trackDropFolder = "";
        root.dragOverSide = false;
        root.treeScroll = 0;
    }
    function updateTrackDrop() {
        const f = sideFlick.mapFromItem(null, root.dragScene.x, root.dragScene.y);
        if (!root.sideTree || !root.treeForDrag || f.x < 0 || f.x > sideFlick.width || f.y < 0 || f.y > sideBar.height) {
            root.clearTrackDrop();
            return;
        }
        root.dragOverSide = true;
        const edge = root.u * 1.5;
        root.treeScroll = f.y > sideFlick.height - edge ? 1 : (f.y < edge ? -1 : 0);
        let row = null;
        if (f.y <= sideFlick.height) {
            const p = sideColumn.mapFromItem(null, root.dragScene.x, root.dragScene.y);
            const section = sideColumn.childAt(sideColumn.width / 2, p.y);
            row = section ? section.childAt(section.width / 2, p.y - section.y) : null;
        }
        const entry = row && row.isTreeRow ? row.modelData : null;
        root.trackDropId = entry && !entry.isFolder ? entry.id : "";
        root.trackDropFolder = entry && entry.isFolder && !entry.open ? entry.key : "";
    }
    // Held over a closed folder: it opens.
    onTrackDropFolderChanged: {
        if (root.trackDropFolder !== "")
            openFolderTimer.restart();
        else
            openFolderTimer.stop();
    }
    Timer {
        id: openFolderTimer

        interval: 600
        onTriggered: {
            const key = root.trackDropFolder;
            if (key !== "" && root.dragging && !root.openFolders[key])
                root.toggleFolder(key);
            Qt.callLater(root.updateTrackDrop);
        }
    }
    function dragMove(scenePoint) {
        const p = root.mapFromItem(null, scenePoint.x, scenePoint.y);
        root.dragPoint = p;
        root.dragOverBar = p.y >= root.height - root.barHeight;
        // PREPARATION: over a waveform of the deck.
        if (root.prep) {
            const d = prepDeck.mapFromItem(null, scenePoint.x, scenePoint.y);
            prepDeck.dropGroup = prepDeck.groupAt(d.x, d.y);
        }
        root.dragScene = scenePoint;
        root.updateTrackDrop();
        root.reorderMove();
    }
    function dragEnd(info, url) {
        const over = root.dragOverBar;
        const prepGroup = root.prep ? prepDeck.dropGroup : "";
        const playlist = root.trackDropId;
        const tracks = root.dragTracks.length > 0 ? root.dragTracks : [Object.assign({}, info, { url: url })];
        root.clearTrackDrop();
        root.dragTracks = [];
        root.dragging = false;
        root.dragOverBar = false;
        prepDeck.dropGroup = "";
        if (playlist !== "") {
            const ids = root.playlistIdsOf(tracks);
            // After the drag has ended: the lists are built anew.
            if (ids.length > 0)
                Qt.callLater(() => Mixxx.PcSync.addTracksToPlaylist(playlist, ids));
        } else if (prepGroup !== "") {
            root.activeGroup = prepGroup;
            // Loaded into the deck at once (the deck of the player may change a moment later).
            Qt.callLater(() => root.dropTrack(info, url, true));
        } else if (over) {
            root.dropTrack(tracks[0], tracks[0].url);
            for (const t of tracks.slice(1))
                root.queueTrack(t, t.url, false);
        } else {
            root.reorderDrop(tracks);
        }
        root.reorderClear();
    }
    // Dropped on the bar: with a track loaded it goes to the queue, otherwise it is loaded
    // (not started).
    function dropTrack(info, url, load) {
        url = String(url || "");
        if (url === "")
            return;
        if (!load && root.current && !root.queueDone) {
            root.queueTrack(info, url, false);
            return;
        }
        root.setList([{ url: url, info: Object.assign({}, info, { url: url }), row: -1 }], 0);
        root.playIndex(0, true);
    }
    function removeFromQueue(i) {
        if (i < 0 || i >= root.queue.length || i === root.queueIndex)
            return;
        const q = root.queue.slice();
        q.splice(i, 1);
        if (i < root.queueIndex)
            root.queueIndex--;
        else if (root.queuedAhead > 0 && i <= root.queueIndex + root.queuedAhead)
            root.queuedAhead--;
        root.queue = q;
    }
    // Removing from the queue can be taken back for a few seconds ("Undo"), as long as nothing
    // else changed it.
    property var queueUndo: null
    function queueChange(text, change) {
        const before = { queue: root.queue, index: root.queueIndex, ahead: root.queuedAhead };
        const top = root.queueTop();
        change();
        if (root.queue.length === before.queue.length)
            return;
        root.queueUndo = { before: before, after: root.queue, text: text };
        queueUndoTimer.restart();
        root.queueScrollBack(top);
    }
    // The row at the top of the list and how far it is scrolled out.
    function queueTop() {
        const i = queueView.indexAt(10, queueView.contentY + 2);
        const row = i >= 0 ? queueView.itemAtIndex(i) : null;
        return { index: row ? i : 0, shift: row ? queueView.contentY - row.y : 0 };
    }
    function queueScrollBack(top) {
        queueView.forceLayout();
        if (top.index <= 0) {
            queueView.positionViewAtBeginning();
            return;
        }
        queueView.positionViewAtIndex(Math.min(top.index, queueView.count - 1), ListView.Beginning);
        queueView.contentY += top.shift;
        queueView.returnToBounds();
    }
    function undoQueueChange() {
        const undo = root.queueUndo;
        root.queueUndo = null;
        if (!undo || undo.after !== root.queue || root.queueDone)
            return;
        // The next track may have started meanwhile.
        const at = undo.before.queue.indexOf(root.queue[root.queueIndex]);
        if (at < 0)
            return;
        const top = root.queueTop();
        root.queue = undo.before.queue;
        root.queueIndex = at;
        root.queuedAhead = Math.max(0, undo.before.ahead - (at - undo.before.index));
        root.queueScrollBack(top);
    }
    onQueueChanged: {
        root.carTell("queue");
        if (root.queueUndo && root.queueUndo.after !== root.queue)
            root.queueUndo = null;
    }
    Timer {
        id: queueUndoTimer

        interval: 5000
        onTriggered: root.queueUndo = null
    }
    function clearQueueAhead() {
        if (root.queueIndex < 0)
            return;
        const q = root.queue.slice();
        q.splice(root.queueStart, root.queuedAhead);
        root.queue = q;
        root.queuedAhead = 0;
    }
    // Computer: the wheel scrolls the lists (dragging with the mouse does not).
    function wheelScroll(view, event) {
        const dy = event.pixelDelta.y !== 0 ? event.pixelDelta.y : event.angleDelta.y / 120 * root.lu * 5;
        const min = view.originY - view.topMargin;
        const max = Math.max(min, view.originY + view.contentHeight - view.height + view.bottomMargin);
        view.contentY = Math.max(min, Math.min(max, view.contentY - dy));
    }
    // ---- PREPARATION on the computer: hold the small waveform of a row to listen into the
    // track from there (preview deck, as in the DJ mode). With a mixer it is heard in the
    // headphones and the decks go on; without one on the normal output, and a deck that plays
    // waits until the mouse button is released.
    property string previewUrl: ""
    property real previewFrac: 0
    property bool previewActive: false
    property bool previewPending: false
    property bool previewWait1: false
    property bool previewWait2: false
    readonly property var previewPlayer: root.desktop ? Mixxx.PlayerManager.getPlayer("[PreviewDeck1]") : null
    readonly property real previewPosition: previewPos.value
    Mixxx.ControlProxy { id: previewPlay; group: "[PreviewDeck1]"; key: "play" }
    Mixxx.ControlProxy { id: previewPos; group: "[PreviewDeck1]"; key: "playposition" }
    Mixxx.ControlProxy { id: previewMain; group: "[PreviewDeck1]"; key: "main_mix" }
    Mixxx.ControlProxy { id: previewVolume; group: "[PreviewDeck1]"; key: "volume" }
    Mixxx.ControlProxy { id: previewHeadphones; group: "[Master]"; key: "headEnabled" }
    Mixxx.ControlProxy { id: previewDeck1; group: "[Channel1]"; key: "play" }
    Mixxx.ControlProxy { id: previewDeck2; group: "[Channel2]"; key: "play" }
    Mixxx.ControlProxy { id: previewDeckVolume; group: root.activeGroup; key: "volume" }
    function previewRow(url, frac) {
        if (!url || !root.prep || !root.previewPlayer)
            return;
        root.previewFrac = Math.max(0, Math.min(0.999, frac));
        root.previewActive = true;
        if (!(previewHeadphones.value > 0)) {
            previewVolume.value = previewDeckVolume.value;
            previewMain.value = 1;
            root.previewWait1 = previewDeck1.value > 0;
            root.previewWait2 = previewDeck2.value > 0;
            if (root.previewWait1)
                previewDeck1.value = 0;
            if (root.previewWait2)
                previewDeck2.value = 0;
        }
        if (url === root.previewUrl && !root.previewPending) {
            previewPos.value = root.previewFrac;
            previewPlay.value = 1;
            return;
        }
        previewPlay.value = 0;
        root.previewUrl = url;
        root.previewPending = true;
        root.previewPlayer.loadTrackFromLocationUrl(url, false);
        previewSeek.restart();
    }
    // Loaded: first to the place, then play (the start of the track is never heard).
    function previewStart() {
        if (!root.previewPending)
            return;
        root.previewPending = false;
        previewSeek.stop();
        previewPos.value = root.previewFrac;
        if (root.previewActive)
            previewPlay.value = 1;
    }
    function stopPreview() {
        if (!root.previewActive)
            return;
        root.previewActive = false;
        previewPlay.value = 0;
        if (previewMain.value > 0) {
            previewMain.value = 0;
            previewVolume.value = 1;
        }
        if (root.previewWait1)
            previewDeck1.value = 1;
        if (root.previewWait2)
            previewDeck2.value = 1;
        root.previewWait1 = root.previewWait2 = false;
    }
    Timer {
        id: previewSeek

        // The loaded signal does not come when the deck has the track already.
        interval: 800
        onTriggered: root.previewStart()
    }
    Connections {
        function onTrackLoaded() {
            if (!root.previewPending)
                root.previewUrl = ""; // loaded by the list of the DJ mode
            root.previewStart();
        }

        target: root.previewPlayer
    }

    // ================= computer, PREPARATION: the tag view =================
    // The list shows the file name and every text of the songs, a click on one edits it. It goes
    // into FLXXX3, into the tags of the file and (with EXPORT) to rekordbox.
    property bool tagMode: false
    readonly property bool tagShown: root.tagMode && root.desktop && root.prep && root.pcSource && !root.historyTab && !root.specialTab
    readonly property bool tagEditing: tagEditor.visible
    function toggleTagMode() {
        if (root.tagShown) {
            root.endTagMode();
            return;
        }
        // Where there is no list of songs: all of them.
        if (root.historyTab || root.specialTab)
            root.selectTab("tracks");
        root.nowPlayingOpen = false;
        root.tagMode = true;
    }
    function endTagMode() {
        if (!root.tagMode)
            return;
        tagEditor.commit();
        tagEditor.close();
        if (root.sortColumn === "file")
            root.setSort("");
        root.tagMode = false;
    }
    // The field of a row at x ("": the number).
    function tagColumnAt(x, width) {
        const cols = root.columns(width);
        return root.tagColumns.find(k => x >= cols[k + "X"] && x < cols[k + "X"] + cols[k]) || "";
    }
    function tagValue(info, column) {
        // (The ending of the file name stays, it is not edited.)
        return column === "file" ? root.fileNameOf(info.url).replace(/\.[^.]*$/, "") : root.fieldOf(info, column);
    }
    function showNote(text) {
        root.tagNote = text;
        tagNoteTimer.restart();
    }
    // False: it cannot be this text (a message says why).
    function saveTag(info, column, text) {
        const before = root.tagValue(info, column);
        if (text === before.trim())
            return true;
        if (column === "file") {
            const problem = Mixxx.PcSync.renameFile(info.url, text);
            if (problem !== "")
                root.showNote(problem);
            return problem === "";
        }
        if (column === "year" && !/^(\d{4})?$/.test(text)) {
            root.showNote("A year has four digits, for example 2026");
            return false;
        }
        root.putTag(info, column, text);
        const fields = {};
        const was = {};
        fields[column] = text;
        was[column] = before;
        root.freePreview();
        Mixxx.PcSync.writeTags(info.url, fields, was);
        return true;
    }
    function putTag(info, column, text) {
        if (column === "comment")
            Mixxx.TrackNotes.setComment(info, text);
        else
            Mixxx.TrackNotes.setField(info, column, text);
    }
    function undoTagEdit(tries) {
        // A field that is just being edited: only that.
        if (tagEditor.changed) {
            tagEditor.close();
            return;
        }
        tagEditor.close();
        const edit = Mixxx.PcSync.undoTagEdit();
        if (edit.busy) {
            // A file is just being written.
            if (tries < 20) {
                undoAgain.tries = tries + 1;
                undoAgain.restart();
            }
            return;
        }
        if (!edit.url)
            return;
        const info = root.pcAll.find(t => t.url !== "" && root.sameUrl(t.url, edit.url)) || { url: edit.url };
        Object.keys(edit.fields).forEach(k => root.putTag(info, k, String(edit.fields[k])));
        root.showNote("Taken back: " + (root.fieldOf(info, "title") || root.fileNameOf(edit.url)));
    }
    // (A url can be written with or without %20.)
    function sameUrl(a, b) {
        if (a === b)
            return true;
        try {
            return decodeURIComponent(a) === decodeURIComponent(b);
        } catch (e) {
            return false;
        }
    }
    Timer {
        id: undoAgain

        property int tries: 0

        interval: 250
        onTriggered: root.undoTagEdit(tries)
    }
    // The preview deck holds its last song open: out of it when nobody listens.
    Mixxx.ControlProxy { id: previewEject; group: "[PreviewDeck1]"; key: "eject" }
    function freePreview() {
        if (!root.desktop || root.previewActive || root.previewPending || previewPlay.value > 0)
            return;
        root.previewUrl = "";
        previewEject.value = 1;
        previewEject.value = 0;
    }
    Connections {
        function onTagFileInPreview() {
            root.freePreview();
        }
        function onTagEditFailed(file, error) {
            root.showNote("Not in the file: " + file + "  ·  " + error);
        }

        target: Mixxx.PcSync
    }

    // ---- PREPARATION: keys of the list (PrepKeys) ----
    // The row of selectedUrl (a song can be in a list twice).
    property int selectedIndex: -1
    function chosenIndex() {
        const list = root.simpleList;
        const at = list[root.selectedIndex];
        return at && at.url !== "" && at.url === root.selectedUrl ? root.selectedIndex
            : root.selectedUrl === "" ? -1 : list.findIndex(t => t.url === root.selectedUrl);
    }
    function stepList(by) {
        const list = root.simpleList;
        if (!pcTrackView.visible || list.length === 0)
            return;
        let i = root.chosenIndex();
        // Nothing chosen yet: the first song in view.
        if (i < 0)
            i = Math.max(0, Math.ceil((pcTrackView.contentY - pcTrackView.originY) / root.tableRowHeight)) - by;
        do
            i += by;
        while (list[i] && list[i].url === "");
        if (!list[i])
            return;
        root.clearSelection();
        root.selectedIndex = i;
        root.selectedUrl = list[i].url;
        pcTrackView.positionViewAtIndex(i, ListView.Contain);
    }
    function runKey(id) {
        if (id === "listup" || id === "listdown") {
            root.stepList(id === "listup" ? -1 : 1);
        } else if (id === "load") {
            const i = root.chosenIndex();
            if (i >= 0 && pcTrackView.visible && !(root.current && root.current.url === root.selectedUrl))
                root.playPc(i);
        } else if (id === "search") {
            if (root.searchOpen)
                searchField.forceActiveFocus();
            else
                root.openSearch();
        } else if (id === "tags") {
            root.toggleTagMode();
        } else if (id === "undotag") {
            root.undoTagEdit(0);
        } else if (id === "help") {
            prepKeys.open();
        } else if (id.startsWith("star") && root.current) {
            Mixxx.TrackNotes.setRating(root.current, Number(id.slice(4)));
        }
    }

    // A click on the stars of a row.
    function setRatingFor(info, stars) {
        if (!info || !info.url)
            return;
        Mixxx.TrackNotes.setRating(info, stars === root.ratingOf(info) ? 0 : stars);
    }
    // Space: play / pause (not in PREPARATION, the deck has its own key there).
    Shortcut {
        enabled: root.desktop && !root.prep && !root.popupOpen && !!root.current
        sequence: "Space"
        onActivated: root.togglePlay()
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
            Mixxx.TrackNotes.setRating(root.current, stars === root.rating ? 0 : stars);
    }
    // Sliding over the stars: sets exactly this number (0 at the left edge).
    function setRatingTo(stars) {
        if (root.current && stars !== root.rating)
            Mixxx.TrackNotes.setRating(root.current, stars);
    }
    function setComment(text) {
        if (root.current)
            Mixxx.TrackNotes.setComment(root.current, text);
    }
    // ---- settings of the music player (⋮ > Utility) ----
    // The infos of a track that can be shown, and those that can be changed quickly.
    readonly property var infoFields: [
        { id: "title", t: "Title" }, { id: "artist", t: "Artist" }, { id: "album", t: "Album" },
        { id: "genre", t: "Genre" }, { id: "bpm", t: "BPM" }, { id: "key", t: "Key" },
        { id: "duration", t: "Length" }, { id: "comment", t: "Comment" }, { id: "rating", t: "Rating" }]
    readonly property var editFields: [
        { id: "comment", t: "Comment" }, { id: "genre", t: "Genre" }, { id: "title", t: "Title" },
        { id: "artist", t: "Artist" }, { id: "album", t: "Album" }]
    function listSetting(name, fallback) {
        const v = Mixxx.Config.androidSetting(name, fallback);
        return v === "" ? [] : v.split(",");
    }
    // Phone: the order of the infos in the lists (settings: drag the handle). Key and rating
    // have their own place at the right.
    readonly property var infoStandard: ["title", "artist", "album", "genre", "bpm", "duration", "comment"]
    property var infoOrder: fullOrder(listSetting("player_info_order", ""), infoStandard)
    function moveInfo(from, to) {
        const order = root.infoOrder.slice();
        order.splice(to, 0, order.splice(from, 1)[0]);
        root.infoOrder = order;
        Mixxx.Config.setAndroidSetting("player_info_order", order.join(","));
    }
    property var showLib: listSetting("player_show_lib", "title,artist,duration,rating")
    property var showSongOwn: listSetting("player_show_song", "title,artist,bpm,key,rating")
    property bool showSame: Mixxx.Config.androidSetting("player_show_same", "0") === "1"
    readonly property var showSong: showSame ? showLib : showSongOwn
    property var quickFields: listSetting("player_quick", "comment")
    // The favourite playlists in the song screen (a tap puts the track in).
    property bool showFavs: Mixxx.Config.androidSetting("player_show_favs", "1") === "1"
    property bool showKeys: Mixxx.Config.androidSetting("player_keys", "1") === "1"
    // Computer: the opacity of the window in PLAYER mode (Utility > Window).
    property real windowOpacity: {
        // Default: half see-through.
        const v = parseFloat(Mixxx.Config.androidSetting("player_window_opacity", "0.5"));
        return isNaN(v) ? 0.5 : Math.max(0, Math.min(1, v));
    }
    function setWindowOpacity(value) {
        root.windowOpacity = Math.max(0, Math.min(1, value));
        Mixxx.Config.setAndroidSetting("player_window_opacity", String(root.windowOpacity.toFixed(2)));
    }
    onWindowOpacityChanged: applyWindowOpacity()
    function applyWindowOpacity() {
        if (root.desktop && Window.window && Window.window.setPlayerOpacity)
            Window.window.setPlayerOpacity(root.windowOpacity);
    }
    Component.onCompleted: {
        applyWindowOpacity();
        root.carTell("");
        Mixxx.DeviceStatus.setMediaModes(root.shuffle, root.repeat);
        // Started in the DJ mode: this view is built when the mode is changed the first time, so
        // onActiveChanged did not come and the tracks of the DJ view stayed on the decks.
        if (root.active && (loaded1.value > 0 || loaded2.value > 0 || loaded3.value > 0 || loaded4.value > 0)) {
            console.warn("FLXXX3 player: the decks of the DJ view are emptied");
            root.emptyDecks();
        }
    }
    function saveSettings() {
        Mixxx.Config.setAndroidSetting("player_show_lib", root.showLib.join(","));
        Mixxx.Config.setAndroidSetting("player_show_song", root.showSongOwn.join(","));
        Mixxx.Config.setAndroidSetting("player_show_same", root.showSame ? "1" : "0");
        Mixxx.Config.setAndroidSetting("player_quick", root.quickFields.join(","));
        Mixxx.Config.setAndroidSetting("player_show_favs", root.showFavs ? "1" : "0");
        Mixxx.Config.setAndroidSetting("player_keys", root.showKeys ? "1" : "0");
        Mixxx.Config.setAndroidSetting("player_show_waves", root.showWaves ? "1" : "0");
    }

    // ---- tags read again (changed with another program, Mp3tag for example) ----
    // Phone: only songs that do not come from the computer (it sends the infos of the others,
    // and an older tag of the phone must not replace them there).
    property var tagTracks: ({}) // url -> track
    property int tagsChanged: 0
    property int tagsFailed: 0
    property string tagNote: ""
    function tagUrlsOf(tracks) {
        return tracks.filter(t => t.url && (root.desktop || root.rekordboxIdOf(t) === "")).map(t => String(t.url));
    }
    function readTags(tracks) {
        const urls = root.tagUrlsOf(tracks);
        if (urls.length === 0)
            return;
        const known = Object.assign({}, root.tagTracks);
        for (const t of tracks)
            known[String(t.url)] = t;
        root.tagTracks = known;
        root.tagNote = "Reading tags …";
        tagNoteTimer.stop();
        Mixxx.PcSync.readTags(urls);
    }
    Timer {
        id: tagNoteTimer

        interval: 5000
        onTriggered: root.tagNote = ""
    }
    Connections {
        function onTagsRead(tracks, failed, done, total) {
            Mixxx.TrackNotes.beginBatch();
            for (const tags of tracks) {
                const info = root.tagTracks[tags.url];
                let changed = tags.changed;
                if (info) {
                    const track = Object.assign({}, info, { url: tags.url });
                    const note = Mixxx.TrackNotes.note(tags.url);
                    for (const name of ["title", "artist", "album", "genre"]) {
                        // The phone reads the new text from its library, only a text given in
                        // FLXXX3 would still cover it.
                        if (tags[name] === "" || tags[name] === root.fieldOf(track, name)
                                || (!root.desktop && !(note && note.fields && note.fields[name] !== undefined)))
                            continue;
                        Mixxx.TrackNotes.setField(track, name, tags[name]);
                        changed = true;
                    }
                    if (root.desktop && tags.comment !== "" && root.fieldOf(track, "comment").trim() === "") {
                        Mixxx.TrackNotes.setComment(track, tags.comment);
                        changed = true;
                    }
                }
                if (changed)
                    root.tagsChanged++;
            }
            Mixxx.TrackNotes.endBatch();
            root.tagsFailed += failed;
            if (done < total) {
                root.tagNote = "Reading tags: " + done + " of " + total;
                return;
            }
            root.tagNote = (root.tagsChanged === 0 ? "Tags read, nothing new"
                : root.tagsChanged === 1 ? "New infos for 1 track" : "New infos for " + root.tagsChanged + " tracks")
                + (root.tagsFailed > 0 ? "  ·  " + root.tagsFailed + " not readable" : "");
            root.tagTracks = {};
            root.tagsChanged = 0;
            root.tagsFailed = 0;
            tagNoteTimer.restart();
        }
        target: Mixxx.PcSync
    }

    // A text of a track as changed in FLXXX3 (title, artist, album, genre, comment).
    function fieldOf(info, name) {
        if (!info)
            return "";
        const n = Mixxx.TrackNotes.revision >= 0 && info.url ? Mixxx.TrackNotes.note(info.url) : ({});
        if (name === "comment")
            return n && n.comment !== undefined ? n.comment : (info.comment || "");
        if (n && n.fields && n.fields[name] !== undefined)
            return n.fields[name];
        // (rekordbox makes 60771 of a whole date like 20180323: that is no year.)
        if (name === "year" && info.year > 9999)
            return "";
        return String(info[name] || "");
    }
    // "Song.mp3" of a file url.
    function fileNameOf(url) {
        const name = String(url || "").split("/").pop();
        try {
            return decodeURIComponent(name);
        } catch (e) {
            return name;
        }
    }
    function setField(name, value) {
        if (!root.current)
            return;
        if (name === "comment")
            root.setComment(value);
        else
            Mixxx.TrackNotes.setField(root.current, name, value);
    }
    function keyTextOf(info) {
        return info ? String(info.keyText || info.key || "") : "";
    }
    // As shown (no mark for a key FLXXX3 is not sure about: user wish).
    function keyShownOf(info) {
        return root.keyTextOf(info);
    }
    // The two lines of a track in the lists, after the settings.
    function rowTexts(info, extra) {
        const show = root.showLib;
        const parts = [];
        let main = "";
        for (const id of root.infoOrder) {
            if (show.indexOf(id) < 0)
                continue;
            let v = "";
            if (id === "bpm")
                v = info.bpm > 0 ? Number(info.bpm).toFixed(2) + " BPM" : "";
            else if (id === "key")
                v = root.keyShownOf(info);
            else if (id === "duration")
                v = info.duration > 0 ? root.timeText(info.duration) : "";
            else
                v = root.fieldOf(info, id);
            if (v === "")
                continue;
            if (main === "" && (id === "title" || id === "artist"))
                main = v;
            else
                parts.push(v);
        }
        if (extra)
            parts.push(extra);
        return [main || root.fieldOf(info, "title") || root.fieldOf(info, "artist"), parts.join("  ·  ")];
    }

    // ---- matching keys (Camelot wheel): the same key, one step around and the other mode ----
    function camelot(text) {
        const t = String(text || "").trim();
        let m = t.match(/^0?(\d{1,2})\s*([ABab])$/);
        if (m)
            return { n: parseInt(m[1]), l: m[2].toUpperCase() };
        m = t.match(/^(\d{1,2})\s*([mdMD])$/); // Open Key
        if (m)
            return { n: ((parseInt(m[1]) + 6) % 12) + 1, l: m[2].toLowerCase() === "m" ? "A" : "B" };
        m = t.match(/^([A-Ga-g])\s*([#♯b♭]?)\s*(m|min|moll|minor)?$/);
        if (!m)
            return null;
        const base = { C: 0, D: 2, E: 4, F: 5, G: 7, A: 9, B: 11 }[m[1].toUpperCase()];
        const pc = (base + (m[2] === "#" || m[2] === "♯" ? 1 : m[2] === "b" || m[2] === "♭" ? -1 : 0) + 12) % 12;
        const minor = !!m[3];
        // Camelot number of each pitch class (major: B, minor: A).
        const major = [8, 3, 10, 5, 12, 7, 2, 9, 4, 11, 6, 1];
        const minorN = [5, 12, 7, 2, 9, 4, 11, 6, 1, 8, 3, 10];
        return { n: minor ? minorN[pc] : major[pc], l: minor ? "A" : "B" };
    }
    function keysMatch(a, b) {
        const x = root.camelot(a);
        const y = root.camelot(b);
        if (!x || !y)
            return false;
        if (x.n === y.n)
            return true;
        const d = Math.abs(x.n - y.n);
        return x.l === y.l && (d === 1 || d === 11);
    }
    readonly property string currentKey: root.keyTextOf(root.current)

    function ratingOf(info) {
        const n = Mixxx.TrackNotes.revision >= 0 ? Mixxx.TrackNotes.note(info.url) : ({});
        return n && n.rating !== undefined ? n.rating : (info.rating || 0);
    }

    // ================= PREPARATION: the deck above the library =================
    // PREPARATION with deck 1 and deck 2: everything above the list as low as it goes.
    readonly property bool prepCompact: root.prep
    // Phone: the deck covers the whole screen (the library behind it is not shown); the
    // LIBRARY button or BACK goes to the list, a track from it or the mini player back.
    property bool prepDeckShown: true
    readonly property bool prepPhoneDeck: root.prep && !root.desktop && root.prepDeckShown
    readonly property bool prepBar: root.prep && !root.desktop && !root.prepDeckShown
    DJ.PrepDeck {
        id: prepDeck

        clip: collapsed
        // Phone with the list open: only a bar (PREPARATION, the track, back to the deck).
        collapsed: root.prepBar
        fill: root.prepPhoneDeck
        group: root.activeGroup
        height: !root.prep ? 0 : root.desktop ? implicitHeight
                : root.prepDeckShown ? root.height - root.topInset : Math.round(root.u * 5.4)
        bottomInset: root.desktop ? 0 : root.navInset

        onDeckRequested: root.prepDeckShown = true
        z: root.prepPhoneDeck ? 30 : 0

        onLibraryRequested: root.prepDeckShown = false
        keysEnabled: !root.popupOpen
        levels: nowPlaying.sketchLevels
        player: root
        visible: root.prep

        anchors {
            left: parent.left
            leftMargin: root.sideWidth
            right: parent.right
            // The bar lies below the tabs (search: below the search field), the open deck covers
            // the screen.
            top: !root.prepBar ? parent.top : root.searchOpen ? header.bottom : tabRow.bottom
            topMargin: !root.prepBar ? root.topInset : root.searchOpen ? 0 : Math.round(root.u * 0.6)
        }
    }

    // ================= library screen =================
    Item {
        id: header
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        // Computer: the sidebar shows which section or playlist is open. A title only for what it
        // does not show (an artist, an album, the library check).
        readonly property bool titled: !root.searchOpen && (!root.desktop || root.checkTab || root.canGoBack)
        // Without it the source line takes its place.
        readonly property bool slim: root.desktop && !root.searchOpen && !titled
        // A low header, so the list keeps room.
        height: Math.round(root.u * (root.prepCompact ? 2.8 : root.desktop ? 3.4 : 4.0))

        anchors {
            left: parent.left
            leftMargin: root.sideWidth + (root.desktop ? Math.round(root.u * 0.6) : 0)
            right: parent.right
            // Phone: the title line is always at the top, then the tabs, then the bar of PREPARATION.
            top: root.prep && root.desktop ? prepDeck.bottom : parent.top
            topMargin: root.prep && root.desktop ? 0 : root.topInset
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
            font.pixelSize: Math.round(root.f * (root.prepCompact ? 1.3 : root.desktop ? 1.6 : 1.8))
            font.weight: Font.Light
            text: root.desktopTitle()
            visible: header.titled

            anchors {
                left: root.canGoBack ? backIcon.right : parent.left
                leftMargin: Math.round(root.u * 0.8)
                right: headerIcons.left
                rightMargin: root.u
                verticalCenter: parent.verticalCenter
            }
        }
        // Tag view: what it is, "Undo" and the way out (in place of the title).
        Row {
            spacing: Math.round(root.u * 0.7)
            visible: root.tagShown && !root.searchOpen && !header.titled

            anchors {
                left: parent.left
                leftMargin: Math.round(root.u * 1.0)
                verticalCenter: parent.verticalCenter
            }
            Repeater {
                model: [{ id: "done", t: "Done" }, { id: "undo", t: "Undo" }]

                Rectangle {
                    id: tagButton

                    required property var modelData
                    readonly property bool usable: modelData.id === "done" || Mixxx.PcSync.tagUndoCount + Mixxx.PcSync.tagsWaiting > 0

                    anchors.verticalCenter: parent.verticalCenter
                    color: modelData.id === "done" ? (tagButtonArea.pressed ? Qt.darker(root.accent, 1.2) : root.accent) : (tagButtonArea.containsMouse && usable ? Qt.rgba(1, 1, 1, 0.14) : root.card)
                    height: Math.round(root.u * 1.7)
                    opacity: usable ? 1 : 0.4
                    radius: height / 2
                    width: tagButtonText.implicitWidth + Math.round(root.u * 1.6)

                    Text {
                        id: tagButtonText

                        anchors.centerIn: parent
                        color: tagButton.modelData.id === "done" ? "#111111" : root.textMain
                        font.pixelSize: Math.round(root.f * 0.78)
                        font.weight: Font.DemiBold
                        text: tagButton.modelData.t
                    }
                    MouseArea {
                        id: tagButtonArea

                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        enabled: tagButton.usable
                        hoverEnabled: true
                        onClicked: tagButton.modelData.id === "done" ? root.toggleTagMode() : root.undoTagEdit(0)
                    }
                }
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: Mixxx.PcSync.tagsWaiting > 0 ? root.accent : root.textDim
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.75)
                text: Mixxx.PcSync.tagsWaiting > 0
                    ? (Mixxx.PcSync.tagsWaiting === 1 ? "1 change goes" : Mixxx.PcSync.tagsWaiting + " changes go") + " into the file when the song is out of the deck"
                    : "Click a field  ·  Enter: next song  ·  Tab: next field  ·  Esc: leave it as it was"
                width: Math.max(0, Math.min(implicitWidth, header.width - headerIcons.width - Math.round(root.u * 15)))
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
                placeholderText: "Title, artist, album"
                placeholderTextColor: root.textDim
                verticalAlignment: TextInput.AlignVCenter

                // With the word that is being typed: the keyboard of the phone hands it over
                // (text) only when it is finished.
                readonly property string typed: preeditText === "" ? text
                    : text.slice(0, cursorPosition) + preeditText + text.slice(cursorPosition)
                onTypedChanged: searchDebounce.restart()
                onAccepted: root.closeKeyboard()
                Keys.onEscapePressed: root.closeSearch()
            }
            Timer {
                id: searchDebounce

                interval: 120
                onTriggered: {
                    if (!root.searchOpen)
                        return;
                    if (root.pcSource) {
                        if (root.pcSearch === searchField.typed)
                            return;
                        root.pcSearch = searchField.typed;
                        pcTrackView.positionViewAtBeginning();
                    } else if (root.browse) {
                        root.browse.input = searchField.typed;
                        root.browse.applySearch();
                        root.listRevision++;
                    }
                }
            }
        }
        Row {
            id: headerIcons

            spacing: Math.round(root.u * 1.4)

            anchors {
                right: parent.right
                rightMargin: Math.round(root.u * 0.8)
                verticalCenter: parent.verticalCenter
            }

            // PREPARATION: how many tracks are not analysed, "Analyse" for all or the chosen
            // ones; while it runs how far it is and "Stop".
            Row {
                id: analysisRow

                readonly property bool busy: Mixxx.Analysis.running
                readonly property int chosen: root.selectedUnanalysed.length
                readonly property int open: root.unanalysedUrls.length
                readonly property int failed: Mixxx.Analysis.failed.length

                anchors.verticalCenter: parent.verticalCenter
                spacing: Math.round(root.u * 0.6)
                visible: root.desktop && root.prep && root.pcSource && !root.tagShown && (busy || open > 0)

                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Math.round(root.u * 0.2)

                    Text {
                        color: root.textDim
                        font.pixelSize: Math.round(root.f * 0.78)
                        text: analysisRow.busy ? "Analysing " + Mixxx.Analysis.current + " of " + Mixxx.Analysis.total
                            : analysisRow.open + " not analysed" + (analysisRow.failed > 0 ? " (" + analysisRow.failed + " unreadable)" : "")
                    }
                    Rectangle {
                        color: "#3a3a44"
                        height: Math.max(3, Math.round(root.u * 0.2))
                        radius: height / 2
                        visible: analysisRow.busy
                        width: Math.round(root.u * 9)

                        Rectangle {
                            color: root.accent
                            height: parent.height
                            radius: height / 2
                            width: parent.width * Mixxx.Analysis.progress
                        }
                    }
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    color: analysisTap.pressed ? Qt.darker(root.accent, 1.2) : analysisRow.busy ? root.card : root.accent
                    height: Math.round(root.u * 1.7)
                    radius: height / 2
                    width: analysisText.implicitWidth + Math.round(root.u * 1.6)

                    Text {
                        id: analysisText

                        anchors.centerIn: parent
                        color: analysisRow.busy ? root.textMain : "#111111"
                        font.pixelSize: Math.round(root.f * 0.78)
                        font.weight: Font.DemiBold
                        text: analysisRow.busy ? "Stop" : analysisRow.chosen > 0 ? "Analyse " + analysisRow.chosen + " selected" : "Analyse all"
                    }
                    MouseArea {
                        id: analysisTap

                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            if (analysisRow.busy)
                                Mixxx.Analysis.stop();
                            else
                                Mixxx.Analysis.analyze(analysisRow.chosen > 0 ? root.selectedUnanalysed : root.unanalysedUrls);
                        }
                    }
                }
            }

            // WLAN SYNC: "Connect phone" on the computer, "Connect to PC" on the phone.
            // Size of the rows (and their text) in the library: small, medium, large.
            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: Math.round(root.u * 0.15)
                visible: !root.searchOpen

                Repeater {
                    model: [{ id: "s", size: 0.62 }, { id: "m", size: 0.82 }, { id: "l", size: 1.05 }]

                    Rectangle {
                        required property var modelData
                        readonly property bool chosen: root.rowSize === modelData.id

                        anchors.bottom: parent.bottom
                        color: chosen ? Qt.rgba(1, 0.48, 0.1, 0.16) : (sizeHover.hovered ? Qt.rgba(1, 1, 1, 0.08) : "transparent")
                        height: Math.round(root.u * 1.9)
                        radius: Math.round(root.u * 0.3)
                        width: Math.round(root.u * 1.7)

                        Text {
                            anchors.centerIn: parent
                            color: parent.chosen ? root.accent : root.textDim
                            font.pixelSize: Math.round(root.f * parent.modelData.size)
                            font.weight: Font.DemiBold
                            text: "A"
                        }
                        HoverHandler {
                            id: sizeHover
                        }
                        TapHandler {
                            onTapped: root.setRowSize(parent.modelData.id)
                        }
                    }
                }
            }
            // WLAN SYNC on the phone: "Connect to PC" as an orange round button.
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                color: syncTap.pressed ? Qt.darker(root.accent, 1.2) : root.accent
                height: Math.round(root.u * 2.4)
                radius: height / 2
                visible: !root.searchOpen && !root.desktop
                width: height

                DJ.PlayerIcon {
                    anchors.centerIn: parent
                    color: "#111111"
                    height: Math.round(parent.height * 0.6)
                    name: "sync"
                    width: height
                }
                TapHandler {
                    id: syncTap

                    margin: root.u * 0.4
                    onTapped: syncDialog.open()
                }
            }
            DJ.PlayerIcon {
                color: root.textMain
                height: Math.round(root.u * 2.1)
                name: root.searchOpen ? "close" : "search"
                // X: empties the search, it stays open (back arrow, BACK, ESC: closes it).
                opacity: root.searchOpen && searchField.typed === "" ? 0.3 : 1
                width: height

                TapHandler {
                    margin: root.u * 0.5
                    onTapped: root.searchOpen ? root.clearSearch() : root.openSearch()
                }
            }
            DJ.PlayerIcon {
                color: root.textMain
                height: Math.round(root.u * 2.1)
                name: "more"
                visible: !root.desktop
                width: height

                TapHandler {
                    margin: root.u * 0.5
                    onTapped: settingsDialog.open()
                }
            }
        }
    }
    // ---- tabs (chips) ----
    ListView {
        id: tabRow
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        clip: true
        height: Math.round(root.u * 2.3)
        model: root.shownTabs
        orientation: ListView.Horizontal
        spacing: Math.round(root.u * 0.45)
        visible: !root.searchOpen && !root.desktop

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
                // How many songs (All Tracks, Queue, History).
                text: parent.modelData.t + (root.sideCount(parent.modelData.id) !== "" ? "  " + root.sideCount(parent.modelData.id) : "")
            }
            TapHandler {
                // Tapped again: back to the top of the list.
                onTapped: {
                    if (parent.active && !root.searchOpen && root.detail === "" && root.pcStack.length === 0 && root.pcPlaylist === "" && root.pcValue === "")
                        root.scrollToTop();
                    else
                        root.selectTab(parent.modelData.id);
                }
                // Hold: which sections are shown.
                onLongPressed: root.openMenuAt(sectionMenu, null, 0, 0)
            }
        }
    }
    // Source line: which stick / the device, a tap chooses another one.
    Row {
        id: sourceLine
        // PREPARATION with 2 DECKS: not shown (room for the list; the source is in the side bar).
        height: root.prepCompact ? 0 : implicitHeight
        visible: !root.prepCompact
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        spacing: Math.round(root.u * 0.4)

        anchors {
            left: parent.left
            leftMargin: root.sideWidth + Math.round(root.u * (root.desktop ? 1.6 : 1.0))
            top: header.slim ? header.top : root.prepBar ? prepDeck.bottom : root.searchOpen || root.desktop ? header.bottom : tabRow.bottom
            topMargin: header.slim ? Math.round((header.height - height) / 2) : Math.round(root.u * (root.desktop ? 0 : 0.6))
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
            elide: Text.ElideRight
            font.pixelSize: Math.round(root.f * 0.8)
            text: (root.sourceName() || "No source") + "  ·  " + (root.checkTab ? (root.desktop ? Mixxx.PcSync.trackCount + " tracks in rekordbox, " + Mixxx.PcSync.matchedCount + " found on the disk"
                                 : Mixxx.PcSync.trackCount + " tracks of the PC, " + Mixxx.PcSync.matchedCount + " found on this " + root.deviceName().toLowerCase()) : root.queueTab ? root.queueShown.length + " tracks" : root.showTracks ? (root.historyTab ? root.historyTracks.length : root.pcSource ? root.pcTracks.length : (root.listRevision >= 0 && root.tracklist ? root.tracklist.rowCount() : 0)) + " tracks" : root.entries.length + " entries")
        }
        TapHandler {
            onTapped: root.oneLibrary ? folderDialog.openList() : sourceMenu.open()
        }
    }

    // Source PC, playlists: where you are ("Playlists › Folder › Sub folder"); each part
    // jumps back there.
    Flickable {
        id: crumbBar
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        clip: true
        contentWidth: crumbRow.width
        flickableDirection: Flickable.HorizontalFlick
        height: root.showCrumbs ? Math.round(root.u * 2.4) : 0
        visible: root.showCrumbs

        anchors {
            left: parent.left
            leftMargin: root.sideWidth + Math.round(root.u * (root.desktop ? 1.2 : 0.6))
            right: parent.right
            rightMargin: Math.round(root.u * 0.6)
            top: header.slim ? header.bottom : sourceLine.bottom
            topMargin: root.showCrumbs ? Math.round(root.u * 0.5) : 0
        }

        Row {
            id: crumbRow

            height: parent.height
            spacing: Math.round(root.u * 0.2)

            Repeater {
                model: root.showCrumbs ? [{ name: "Playlists", level: -1 }].concat(root.pcStack.map((n, i) => ({ name: n.name, level: i })))
                    .concat(root.pcPlaylist !== "" ? [{ name: root.detail, level: -2 }] : []) : []

                delegate: Row {
                    required property var modelData
                    required property int index
                    readonly property bool last: modelData.level === -2 || (root.pcPlaylist === "" && modelData.level === root.pcStack.length - 1)

                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Math.round(root.u * 0.2)

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: root.textDim
                        font.pixelSize: Math.round(root.f * 0.9)
                        text: "›"
                        visible: parent.index > 0
                    }
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        color: parent.last ? "#2c2433" : (crumbTap.pressed ? "#2a2a32" : "#1c1c22")
                        border.color: parent.last ? root.accent : "transparent"
                        border.width: 1
                        height: Math.round(root.u * 1.9)
                        radius: height / 2
                        width: crumbText.implicitWidth + Math.round(root.u * 1.4)

                        Text {
                            id: crumbText

                            anchors.centerIn: parent
                            color: parent.parent.last ? root.accent : root.textMain
                            font.pixelSize: Math.round(root.f * 0.8)
                            font.weight: parent.parent.last ? Font.DemiBold : Font.Normal
                            text: (parent.parent.modelData.level === -2 ? "♪ " : (parent.parent.modelData.level >= 0 ? "▸ " : "")) + parent.parent.modelData.name
                        }
                        MouseArea {
                            id: crumbTap

                            anchors.fill: parent
                            enabled: !parent.parent.last
                            onClicked: root.pcJump(parent.parent.modelData.level)
                        }
                    }
                }
            }
        }
    }


    // ---- computer: the names of the table columns ----
    DJ.PlayerTableRow {
        id: tableHeader
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        extra: root.historyTab ? "played" : ""
        header: true
        height: root.desktop && (root.showTracks || root.historyTab) ? Math.round(root.lu * 2.2) : 0
        player: root
        visible: height > 0

        anchors {
            left: parent.left
            leftMargin: root.sideWidth + Math.round(root.u * 0.8)
            right: parent.right
            rightMargin: Math.round(root.u * 0.8)
            top: crumbBar.bottom
            topMargin: Math.round(root.u * 0.6)
        }
        Rectangle {
            anchors.bottom: parent.bottom
            color: Qt.rgba(1, 1, 1, 0.08)
            height: 1
            width: parent.width
        }
        // A right click on the column names: choose the columns.
        MouseArea {
            acceptedButtons: Qt.RightButton
            anchors.fill: parent
            onClicked: mouse => {
                if (root.tagShown)
                    return;
                const p = tableHeader.mapToItem(Overlay.overlay, mouse.x, mouse.y);
                columnMenu.atX = p.x;
                columnMenu.atY = p.y;
                columnMenu.open();
            }
        }
        // A click on a column name sorts (the library of the computer; not the history),
        // dragging it moves the column.
        property string movedColumn: ""
        property real movedX: 0
        // In front of which column it goes ("" = to the end).
        property string movedBefore: ""
        function moveTo(x) {
            tableHeader.movedX = x;
            const next = root.shownColumns().find(k => x < tableHeader.cols[k + "X"] + tableHeader.cols[k] / 2);
            tableHeader.movedBefore = next || "";
        }
        Repeater {
            model: ["num"].concat(root.allColumns)

            MouseArea {
                id: columnArea

                required property string modelData
                property real pressX: 0
                property bool moved: false

                acceptedButtons: Qt.LeftButton
                cursorShape: Qt.PointingHandCursor
                height: parent.height
                visible: width > 0
                width: tableHeader.cols[modelData] || 0
                x: tableHeader.cols[modelData + "X"] || 0
                z: 1

                preventStealing: true

                onCanceled: tableHeader.movedColumn = ""
                onClicked: {
                    if (!moved && root.pcSource && !root.historyTab)
                        root.clickColumn(modelData);
                }
                onPositionChanged: mouse => {
                    if (modelData === "num" || root.tagShown || (!moved && Math.abs(mouse.x - pressX) < root.u * 0.6))
                        return;
                    moved = true;
                    tableHeader.movedColumn = modelData;
                    tableHeader.moveTo(mapToItem(tableHeader, mouse.x, 0).x);
                }
                onPressed: mouse => {
                    moved = false;
                    pressX = mouse.x;
                }
                onReleased: {
                    if (tableHeader.movedColumn === "")
                        return;
                    tableHeader.movedColumn = "";
                    // Later: the new order builds these areas again.
                    Qt.callLater(root.moveColumn, modelData, tableHeader.movedBefore);
                }
            }
        }
        // While a column is dragged: where it goes, and its name at the mouse.
        Rectangle {
            color: root.accent
            height: parent.height
            visible: tableHeader.movedColumn !== ""
            width: Math.max(2, Math.round(root.u * 0.14))
            x: Math.min(tableHeader.width - width, tableHeader.movedBefore !== "" ? tableHeader.cols[tableHeader.movedBefore + "X"] : tableHeader.width)
            z: 3
        }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            border.color: root.accent
            border.width: 1
            color: "#f026262e"
            height: Math.round(parent.height * 0.86)
            radius: Math.round(root.u * 0.3)
            visible: tableHeader.movedColumn !== ""
            width: movedName.implicitWidth + Math.round(root.u * 1.2)
            x: Math.max(0, Math.min(tableHeader.width - width, tableHeader.movedX - width / 2))
            z: 4

            Text {
                id: movedName

                readonly property var choice: root.tableColumnChoices.find(c => c.id === tableHeader.movedColumn)

                anchors.centerIn: parent
                color: "#ffffff"
                font.pixelSize: Math.round(root.f * 0.7)
                text: choice ? choice.t : "Title"
            }
        }
        // Drag the edge between two column names to change the width (the line follows the
        // mouse; nothing to the left of it moves, see dragColumn()).
        Repeater {
            model: root.allColumns

            Item {
                id: grip

                required property string modelData
                property real startX: 0
                property var startCols: null
                property bool moved: false

                height: parent.height
                visible: tableHeader.cols[modelData] > 0 && tableHeader.cols.last !== modelData
                width: Math.round(root.u * 0.9)
                x: tableHeader.cols[modelData + "X"] + tableHeader.cols[modelData] - Math.round(width / 2)
                z: 2

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.verticalCenter: parent.verticalCenter
                    color: gripArea.pressed ? root.accent : (gripArea.containsMouse ? Qt.rgba(1, 1, 1, 0.55) : Qt.rgba(1, 1, 1, 0.12))
                    height: Math.round(parent.height * 0.5)
                    width: gripArea.pressed || gripArea.containsMouse ? 2 : 1
                }
                MouseArea {
                    id: gripArea

                    acceptedButtons: Qt.LeftButton
                    anchors.fill: parent
                    cursorShape: Qt.SplitHCursor
                    hoverEnabled: true
                    preventStealing: true
                    onPositionChanged: mouse => {
                        if (!pressed)
                            return;
                        const dx = mapToItem(tableHeader, mouse.x, 0).x - grip.startX;
                        if (!grip.moved && Math.abs(dx) < 2)
                            return;
                        grip.moved = true;
                        root.dragColumn(grip.startCols, grip.modelData, dx);
                    }
                    onPressed: mouse => {
                        grip.startX = mapToItem(tableHeader, mouse.x, 0).x;
                        grip.startCols = tableHeader.cols;
                        grip.moved = false;
                    }
                    onCanceled: {
                        if (grip.moved)
                            root.saveColumnWidths();
                    }
                    onReleased: {
                        if (grip.moved)
                            root.saveColumnWidths();
                    }
                }
            }
        }
        Popup {
            // ESC closes it (keyboard focus while open).
            focus: true
            id: columnMenu

            // Where it was clicked, but always whole in the window (it moves up); in a very low
            // window the list scrolls.
            property real atX: 0
            property real atY: 0
            parent: Overlay.overlay
            x: parent ? Math.round(Math.max(4, Math.min(atX, parent.width - width - 4))) : 0
            y: parent ? Math.round(Math.max(4, Math.min(atY, parent.height - height - 4))) : 0
            height: Math.min(columnList.implicitHeight + topPadding + bottomPadding, parent ? parent.height - 8 : 10000)

            // A click beside it only closes it (it does not sort or select below it).
            modal: true
            Overlay.modal: Rectangle {
                color: "transparent"
            }

            padding: Math.round(root.u * 0.4)
            width: Math.round(root.u * 11)

            background: Rectangle {
                border.color: Qt.rgba(1, 1, 1, 0.1)
                border.width: 1
                color: "#18181c"
                radius: Math.round(root.u * 0.4)
            }
            contentItem: Flickable {
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                contentHeight: columnList.implicitHeight
                interactive: contentHeight > height + 1

                ScrollBar.vertical: ScrollBar {
                    policy: columnMenu.contentItem.interactive ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                }

                Column {
                    id: columnList

                    width: parent.width

                    Text {
                        bottomPadding: Math.round(root.u * 0.3)
                        color: "#7a7a84"
                        font.letterSpacing: 0.8
                        font.pixelSize: Math.round(root.f * 0.6)
                        leftPadding: Math.round(root.u * 0.6)
                        text: "COLUMNS"
                        topPadding: Math.round(root.u * 0.3)
                    }
                    Repeater {
                        model: root.tableColumnChoices.filter(c => c.id !== "waveform" || root.prep)

                        Rectangle {
                            required property var modelData
                            readonly property bool on: root.tableCols.indexOf(modelData.id) >= 0

                            color: choiceHover.hovered ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                            height: Math.round(root.u * 2.0)
                            radius: Math.round(root.u * 0.25)
                            width: parent.width

                            DJ.PlayerIcon {
                                id: choiceCheck

                                anchors.left: parent.left
                                anchors.leftMargin: Math.round(root.u * 0.5)
                                anchors.verticalCenter: parent.verticalCenter
                                color: root.accent
                                height: Math.round(root.u * 0.9)
                                name: "check"
                                opacity: parent.on ? 1 : 0
                                width: height
                            }
                            Text {
                                anchors.left: choiceCheck.right
                                anchors.leftMargin: Math.round(root.u * 0.6)
                                anchors.verticalCenter: parent.verticalCenter
                                color: parent.on ? "#ffffff" : "#a6a6b0"
                                font.pixelSize: Math.round(root.f * 0.78)
                                text: parent.modelData.t
                            }
                            HoverHandler {
                                id: choiceHover
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: root.toggleTableColumn(parent.modelData.id)
                            }
                        }
                    }
                    Text {
                        color: "#7a7a84"
                        font.pixelSize: Math.round(root.f * 0.62)
                        leftPadding: Math.round(root.u * 0.6)
                        rightPadding: Math.round(root.u * 0.6)
                        bottomPadding: Math.round(root.u * 0.3)
                        text: "Drag a column name to move the column."
                        topPadding: Math.round(root.u * 0.4)
                        width: parent.width
                        wrapMode: Text.WordWrap
                    }
                    Rectangle {
                        color: resetHover.hovered ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                        height: Math.round(root.u * 2.0)
                        radius: Math.round(root.u * 0.25)
                        visible: root.columnOrder.join() !== root.columnStandard.join()
                        width: parent.width

                        Text {
                            anchors.left: parent.left
                            anchors.leftMargin: Math.round(root.u * 0.6)
                            anchors.verticalCenter: parent.verticalCenter
                            color: root.accent
                            font.pixelSize: Math.round(root.f * 0.78)
                            text: "Standard order"
                        }
                        HoverHandler {
                            id: resetHover
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.setColumnOrder([])
                        }
                    }
                }
            }
        }
    }

    // ---- list of entries (playlists, artists, albums, folders) ----
    ListView {
        id: entryView
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        bottomMargin: root.desktop ? root.u : root.bottomRoom - root.listInset
        clip: true
        // Phone: not while a playlist is dragged (it scrolls at the edges then).
        interactive: !root.desktop && !root.treeDrag
        // The same list keeps its place (see pcTrackView).
        readonly property var rows: root.entries
        property string shownKey: ""
        onRowsChanged: {
            const key = root.placeKey();
            root.setRows(entryView, rows, key === shownKey);
            shownKey = key;
        }
        visible: !root.showTracks && !root.specialTab

        WheelHandler {
            enabled: root.desktop
            onWheel: event => root.wheelScroll(entryView, event)
        }

        // Phone: above the playlists.
        header: Item {
            height: comparePill.visible ? Math.round(root.u * 3.2) : 0
            width: ListView.view ? ListView.view.width : 0

            ToolChip {
                id: comparePill

                text: "Compare playlists …"
                visible: !root.desktop && root.canCompare && !root.searchOpen
                x: Math.round(root.u * 1.0)
                y: Math.round(root.u * 0.4)
                onClicked: playlistCompare.openFor("")
            }
        }
        // Free space below the list: hold / right click for a new playlist or folder at the
        // top level (rekordbox library).
        footer: Item {
            height: Math.round(root.lu * 6)
            width: ListView.view ? ListView.view.width : 0

            TapHandler {
                enabled: root.pcSource && root.tab === "playlists" && Mixxx.PcSync.playlistsEditable
                onLongPressed: playlistActions.openFor(null)
            }
            MouseArea {
                acceptedButtons: Qt.RightButton
                anchors.fill: parent
                enabled: root.pcSource && root.tab === "playlists" && Mixxx.PcSync.playlistsEditable
                onClicked: mouse => playlistActions.openFor(null, parent, mouse.x, mouse.y)
            }
        }

        anchors {
            bottom: parent.bottom
            bottomMargin: root.barHeight + root.listInset
            left: parent.left
            leftMargin: root.sideWidth + (root.desktop ? Math.round(root.u * 0.8) : 0)
            right: parent.right
            rightMargin: root.desktop ? Math.round(root.u * 0.8) : 0
            top: crumbBar.bottom
            topMargin: Math.round(root.u * 0.5)
        }

        delegate: Rectangle {
            id: entryRow

            required property var modelData
            // Source PC, playlists: folders and playlists look different.
            readonly property bool pcList: root.tab === "playlists" || root.tab === "folders"
            // A folder that opens below itself (tree).
            readonly property bool pcFolder: !!modelData.isFolder
            readonly property bool folderLike: pcFolder || (root.tab === "folders" && !modelData.tracksHere)
            readonly property bool listLike: !folderLike && pcList
            // Inside an open folder: further right.
            readonly property real indent: (modelData.depth || 0) * Math.round(root.lu * 1.6)
            // Phone: playlists and folders of rekordbox can be moved (hold, then drag).
            readonly property bool isTreeRow: root.pcSource && root.tab === "playlists" && !root.searchOpen && !!modelData.id
            readonly property string dropMode: root.treeDropId === modelData.id && modelData.id ? root.treeDropMode : ""
            readonly property bool beingDragged: !!root.treeDrag && root.treeDrag.id === modelData.id
            // Held: lifted; a move then drags it, letting go opens its menu.
            property bool held: false
            property bool dragged: false
            property point holdPos: Qt.point(0, 0)

            border.color: root.accent
            border.width: dropMode === "into" || held ? 1 : 0
            color: dropMode === "into" ? Qt.rgba(1, 0.48, 0.1, 0.22) : held ? "#2c2c36" : entryTap.pressed ? "#24242c" : (pcFolder ? Qt.rgba(1, 1, 1, 0.035) : "transparent")
            opacity: beingDragged ? 0.45 : 1
            scale: held && !dragged ? 1.02 : 1
            z: held ? 2 : 0
            height: Math.round(root.lu * 3.4)
            width: ListView.view.width

            // Folder: a drawn folder in amber, with an arrow at the right.
            Item {
                id: folderIcon

                height: Math.round(root.lu * 2.4)
                visible: entryRow.folderLike
                width: height

                anchors {
                    left: parent.left
                    leftMargin: Math.round(root.lu * 1.0) + entryRow.indent
                    verticalCenter: parent.verticalCenter
                }

                Rectangle {
                    color: "#c98a1e"
                    height: parent.height * 0.22
                    radius: height * 0.3
                    width: parent.width * 0.45
                    x: parent.width * 0.04
                    y: parent.height * 0.14
                }
                Rectangle {
                    color: root.accent
                    height: parent.height * 0.62
                    radius: parent.height * 0.08
                    width: parent.width * 0.92
                    x: parent.width * 0.04
                    y: parent.height * 0.26
                }
            }
            Text {
                id: folderArrow

                color: root.textDim
                font.pixelSize: Math.round(root.lf * 1.5)
                rotation: entryRow.modelData.open ? 90 : 0
                text: "›"
                visible: entryRow.pcFolder

                Behavior on rotation {
                    NumberAnimation {
                        duration: 120
                    }
                }

                anchors {
                    right: parent.right
                    rightMargin: Math.round(root.lu * 1.2)
                    verticalCenter: parent.verticalCenter
                }
            }
            // Playlist of the computer: a list symbol.
            Rectangle {
                height: Math.round(root.lu * 2.4)
                radius: Math.round(root.lu * 0.35)
                color: "#2a2233"
                visible: entryRow.listLike
                width: height

                anchors {
                    left: parent.left
                    leftMargin: Math.round(root.lu * 1.0) + entryRow.indent
                    verticalCenter: parent.verticalCenter
                }

                Text {
                    anchors.centerIn: parent
                    color: root.accent
                    font.pixelSize: Math.round(root.lf * (entryRow.modelData.isNew ? 1.4 : 1.1))
                    text: entryRow.modelData.isNew ? "+" : "♪"
                }
            }

            Rectangle {
                id: entryIcon

                readonly property color tint: root.colorFor({ artist: parent.modelData.label || parent.modelData.value, title: "" })

                color: root.tileColor(tint)
                height: Math.round(root.lu * 2.4)
                opacity: entryRow.pcList ? 0 : 1
                radius: root.tab === "artists" ? height / 2 : Math.round(root.lu * 0.35)
                width: height

                anchors {
                    left: parent.left
                    leftMargin: Math.round(root.lu * 1.0) + entryRow.indent
                    verticalCenter: parent.verticalCenter
                }

                Text {
                    anchors.centerIn: parent
                    color: entryIcon.tint
                    font.pixelSize: Math.round(root.lf * 1.0)
                    font.weight: Font.DemiBold
                    text: String(root.entryText(parent.parent.modelData)).trim().charAt(0).toUpperCase()
                }
            }
            Column {
                anchors {
                    left: entryIcon.right
                    leftMargin: Math.round(root.lu * 0.8)
                    right: parent.right
                    rightMargin: entryRow.pcFolder ? Math.round(root.lu * 3) : root.lu
                    verticalCenter: parent.verticalCenter
                }

                Text {
                    color: entryRow.modelData.isNew ? root.textDim : root.textMain
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.lf * 0.95)
                    font.weight: entryRow.pcFolder ? Font.DemiBold : Font.Normal
                    text: (root.isFavourite(entryRow.modelData.id) ? "★ " : "") + root.entryText(parent.parent.modelData)
                    width: parent.width
                }
                Text {
                    color: root.textDim
                    font.pixelSize: Math.round(root.lf * 0.75)
                    text: root.entryCount(parent.parent.modelData)
                    visible: text !== ""
                }
            }
            // Drop marks: a line above / below.
            Rectangle {
                color: root.accent
                height: Math.max(2, Math.round(root.u * 0.12))
                visible: entryRow.dropMode === "before" || entryRow.dropMode === "after"
                width: parent.width
                y: entryRow.dropMode === "before" ? 0 : parent.height - height
            }
            // Tap: open. Hold: lifted; move = drag it (playlists, folders), let go = its menu.
            MouseArea {
                id: entryTap

                anchors.fill: parent
                pressAndHoldInterval: 450
                // Once held, the list does not take the finger away (it scrolls at the edges).
                preventStealing: entryRow.held

                onPressAndHold: mouse => {
                    entryRow.held = true;
                    entryRow.dragged = false;
                    entryRow.holdPos = Qt.point(mouse.x, mouse.y);
                }
                onPositionChanged: mouse => {
                    if (!entryRow.held)
                        return;
                    if (!entryRow.dragged) {
                        if (!entryRow.isTreeRow || !root.playlistEditable(entryRow.modelData))
                            return;
                        if (Math.abs(mouse.x - entryRow.holdPos.x) + Math.abs(mouse.y - entryRow.holdPos.y) < root.u * 0.7)
                            return;
                        entryRow.dragged = true;
                        root.treeDrag = entryRow.modelData;
                    }
                    root.updateEntryDrop(entryRow, mouse.x, mouse.y);
                }
                onReleased: {
                    const wasHeld = entryRow.held;
                    const wasDragged = entryRow.dragged;
                    entryRow.held = false;
                    entryRow.dragged = false;
                    if (wasDragged)
                        root.finishTreeDrag();
                    else if (wasHeld && root.playlistEditable(entryRow.modelData))
                        playlistActions.openFor(entryRow.modelData);
                }
                onCanceled: {
                    entryRow.held = false;
                    if (entryRow.dragged) {
                        entryRow.dragged = false;
                        root.treeDrag = null;
                        root.entryDragRow = null;
                        root.treeScroll = 0;
                        root.clearTreeDrop();
                    }
                }
                onClicked: {
                    if (!entryRow.held)
                        root.openEntry(entryRow.modelData);
                }
            }
            // Computer: a right click on a playlist or folder: its menu.
            MouseArea {
                acceptedButtons: Qt.RightButton
                anchors.fill: parent
                enabled: root.playlistEditable(parent.modelData)
                onClicked: mouse => playlistActions.openFor(parent.modelData, parent, mouse.x, mouse.y)
            }
        }
    }

    // ---- list of tracks ----
    ListView {
        id: trackView
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        bottomMargin: root.desktop ? root.u : root.bottomRoom - root.listInset
        cacheBuffer: Math.round(root.u * 20)
        clip: true
        interactive: !root.desktop
        model: root.showTracks && !root.pcSource && !root.historyTab && !root.specialTab ? root.tracklist : null

        WheelHandler {
            enabled: root.desktop
            onWheel: event => root.wheelScroll(trackView, event)
        }
        onMovementStarted: root.closeKeyboard()
        visible: root.showTracks && !root.pcSource && !root.historyTab && !root.specialTab

        anchors {
            bottom: parent.bottom
            bottomMargin: root.barHeight + root.listInset
            left: parent.left
            leftMargin: root.sideWidth + (root.desktop ? Math.round(root.u * 0.8) : 0)
            right: parent.right
            rightMargin: root.desktop ? Math.round(root.u * 0.8) : 0
            top: root.desktop ? tableHeader.bottom : crumbBar.bottom
            topMargin: Math.round(root.u * (root.desktop ? 0.2 : 0.5))
        }

        delegate: Rectangle {
            id: trackRow

            required property int index
            readonly property var info: root.listRevision >= 0 && root.tracklist ? root.tracklist.rowInfo(index) : ({})
            readonly property bool isCurrent: root.current && root.tracklist && String(root.tracklist.getUrl(index)) === root.current.url
            readonly property bool selected: root.desktop ? root.selectedUrl !== "" && !!root.tracklist && String(root.tracklist.getUrl(index)) === root.selectedUrl
                : root.selecting && !!root.tracklist && !!root.selection[String(root.tracklist.getUrl(index))]
            readonly property var texts: Mixxx.TrackNotes.revision >= 0 ? root.rowTexts(info, "") : ["", ""]

            color: root.desktop ? root.rowColor(isCurrent, rowHover.hovered, index, selected)
                                : selected ? "#3a2a20" : rowTap.pressed ? "#24242c" : (isCurrent ? "#3a2412" : "transparent")
            height: root.tableRowHeight
            // Phone: the texts are above the waveform.
            readonly property bool strip: root.waveStrip
            readonly property real textUp: strip ? -root.waveRoom / 2 : 0
            radius: root.desktop ? Math.round(root.lu * 0.3) : 0

            HoverHandler {
                id: rowHover

                cursorShape: Qt.PointingHandCursor
            }
            width: ListView.view.width

            // Phone: the song that is loaded.
            Rectangle {
                color: root.accent
                height: parent.height
                visible: !root.desktop && trackRow.isCurrent
                width: Math.max(3, Math.round(root.u * 0.35))
            }

            // Phone: the number of the track.
            Text {
                id: cover

                color: trackRow.isCurrent ? root.accent : "#7e7e88"
                font.pixelSize: Math.round(root.lf * 0.74)
                font.weight: Font.Medium
                fontSizeMode: Text.HorizontalFit
                horizontalAlignment: Text.AlignLeft
                text: String(trackRow.index + 1)
                visible: !root.desktop
                opacity: root.selecting ? 0 : 1
                width: Math.round(root.lu * 1.9)

                anchors {
                    left: parent.left
                    leftMargin: Math.round(root.u * 1.0)
                    verticalCenter: parent.verticalCenter
                    verticalCenterOffset: trackRow.textUp
                }
            }
            // Phone, choosing several: a tick in place of the number.
            Rectangle {
                anchors.centerIn: cover
                border.color: trackRow.selected ? root.accent : "#6e6e78"
                border.width: Math.max(1, Math.round(root.lu * 0.1))
                color: trackRow.selected ? root.accent : "transparent"
                height: Math.round(root.lu * 1.5)
                radius: height / 2
                visible: root.selecting
                width: height

                DJ.PlayerIcon {
                    anchors.centerIn: parent
                    color: "#111111"
                    height: Math.round(parent.height * 0.75)
                    name: "check"
                    visible: trackRow.selected
                    width: height
                }
            }
            Column {
                spacing: Math.round(root.lu * 0.1)
                visible: !root.desktop

                anchors {
                    left: cover.right
                    leftMargin: Math.round(root.lu * 0.5)
                    right: stars.left
                    rightMargin: Math.round(root.lu * 0.6)
                    verticalCenter: parent.verticalCenter
                    verticalCenterOffset: trackRow.textUp
                }

                Text {
                    color: trackRow.isCurrent ? root.accent : root.textMain
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.lf * 0.95)
                    font.weight: Font.DemiBold
                    text: trackRow.texts[0]
                    width: parent.width
                }
                Text {
                    color: root.textDim
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.lf * 0.78)
                    text: trackRow.texts[1]
                    visible: text !== ""
                    width: parent.width
                }
            }
            // The key at the right (settings: shown infos). Matching the current track
            // (settings: matching keys): highlighted.
            Rectangle {
                id: keyBadge

                readonly property string key: root.keyTextOf(trackRow.info)
                readonly property bool match: root.showKeys && root.currentKey !== "" && !trackRow.isCurrent && root.keysMatch(key, root.currentKey)

                color: match ? Qt.rgba(0.37, 0.83, 0.55, 0.18) : "transparent"
                height: keyBadgeText.implicitHeight + Math.round(root.lu * 0.3)
                radius: Math.round(root.lu * 0.3)
                visible: root.showLib.indexOf("key") >= 0 && key !== "" && !root.desktop
                width: visible ? Math.max(Math.round(root.lu * 2.6), keyBadgeText.implicitWidth + Math.round(root.lu * 0.7)) : 0

                anchors {
                    right: parent.right
                    rightMargin: Math.round(root.lu * 0.8)
                    verticalCenter: parent.verticalCenter
                    verticalCenterOffset: trackRow.textUp
                }
                Text {
                    id: keyBadgeText

                    anchors.centerIn: parent
                    color: parent.match ? "#6ee59c" : root.textDim
                    font.pixelSize: Math.round(root.lf * 0.72)
                    font.weight: parent.match ? Font.Bold : Font.Normal
                    text: root.keyShownOf(trackRow.info)
                }
            }
            Text {
                id: stars

                visible: !root.desktop
                readonly property int n: root.showLib.indexOf("rating") >= 0 && Mixxx.TrackNotes.revision >= 0 && trackRow.info.url ? root.ratingOf(trackRow.info) : 0

                color: root.accent
                font.letterSpacing: Math.round(root.lf * 0.12)
                font.pixelSize: Math.round(root.lf * 0.52)
                text: n > 0 ? "★".repeat(n) : ""

                anchors {
                    right: keyBadge.visible ? keyBadge.left : parent.right
                    rightMargin: keyBadge.visible ? Math.round(root.lu * 0.5) : Math.round(root.lu * 1.0)
                    verticalCenter: parent.verticalCenter
                    verticalCenterOffset: trackRow.textUp
                }
            }
            Loader {
                active: trackRow.strip
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Math.round(root.lu * 0.3)
                anchors.left: cover.right
                anchors.leftMargin: Math.round(root.lu * 0.5)
                anchors.right: parent.right
                anchors.rightMargin: Math.round(root.lu * 0.8)
                height: Math.round(root.lu * 1.3)

                sourceComponent: DJ.PlayerWave {
                    cueSize: 0.5
                    info: trackRow.info
                    player: root
                    rowNumber: trackRow.index
                    view: trackRow.ListView.view
                }
            }
            DJ.PlayerTableRow {
                anchors.fill: parent
                info: trackRow.info
                isCurrent: trackRow.isCurrent
                number: trackRow.index + 1
                player: root
                visible: root.desktop
            }
            TapHandler {
                id: rowTap

                // Computer: a click marks the track, a double click loads it.
                onTapped: {
                    if (root.desktop)
                        root.selectedUrl = String(root.tracklist.getUrl(trackRow.index));
                    else if (root.selecting)
                        root.toggleSelect(trackRow.info, String(root.tracklist.getUrl(trackRow.index)));
                    else if (trackRow.isCurrent)
                        root.nowPlayingOpen = true;
                    else
                        root.playRow(trackRow.index);
                }
                onDoubleTapped: {
                    if (!root.desktop)
                        return;
                    if (trackRow.isCurrent)
                        root.nowPlayingOpen = true;
                    else
                        root.playRow(trackRow.index);
                }
                // Phone: holding a track opens its menu.
                longPressThreshold: root.desktop ? 0.8 : 0.3
                onLongPressed: {
                    if (root.desktop)
                        trackMenu.openFor(trackRow.info, String(root.tracklist.getUrl(trackRow.index)));
                    else
                        root.toggleSelect(trackRow.info, String(root.tracklist.getUrl(trackRow.index)));
                }
            }
            // Computer: drag the track onto the player bar (empty: it loads, playing: queue).
            DragHandler {
                acceptedButtons: Qt.LeftButton
                enabled: root.desktop
                target: null
                onActiveChanged: active ? root.dragBegin(trackRow.texts[0]) : root.dragEnd(trackRow.info, String(root.tracklist.getUrl(trackRow.index)))
                onCentroidChanged: {
                    if (active)
                        root.dragMove(centroid.scenePosition);
                }
            }
            // Computer: a right click opens the menu of the track.
            MouseArea {
                acceptedButtons: Qt.RightButton
                anchors.fill: parent
                onClicked: mouse => trackMenu.openFor(trackRow.info, String(root.tracklist.getUrl(trackRow.index)), parent, mouse.x, mouse.y)
            }
        }

        // Empty list: a hint, on the device without music folders the button to add one.
        Column {
            anchors.centerIn: parent
            spacing: Math.round(root.lu * 0.8)
            visible: root.listRevision >= 0 && root.tracklist && root.tracklist.rowCount() === 0

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: root.textDim
                font.pixelSize: Math.round(root.lf * 0.9)
                text: root.searchOpen ? "Nothing found" : (Mixxx.Library.libraryScanActive ? "Scanning music …" : "No tracks")
            }
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                color: addFolderTap.pressed ? Qt.darker(root.accent, 1.2) : root.accent
                height: Math.round(root.lu * 2.4)
                radius: height / 2
                visible: !root.searchOpen && root.host && root.host.chosenSource === "TABLET"
                width: addFolderText.implicitWidth + Math.round(root.lu * 2)

                Text {
                    id: addFolderText

                    anchors.centerIn: parent
                    color: "#111111"
                    font.pixelSize: Math.round(root.lf * 0.9)
                    font.weight: Font.DemiBold
                    text: "Add music folder"
                }
                TapHandler {
                    id: addFolderTap

                    onTapped: folderDialog.openList()
                }
            }
        }
    }

    // ---- phone: above the tracks: how they are sorted, and the order of a playlist ----
    Item {
        id: phoneListBar

        enabled: !root.libraryBlocked
        height: visible ? Math.round(root.u * 2.8) : 0
        visible: !root.desktop && root.pcSource && root.showTracks && !root.specialTab && !root.historyTab

        anchors {
            left: parent.left
            leftMargin: Math.round(root.u * 1.0)
            right: parent.right
            rightMargin: Math.round(root.u * 1.0)
            top: crumbBar.bottom
            topMargin: visible ? Math.round(root.u * 0.5) : 0
        }

        component ListBarButton: Rectangle {
            id: barButton

            property string label: ""
            property bool strong: false
            property int arrow: 0 // -1 down, 1 up
            signal tapped

            anchors.verticalCenter: parent.verticalCenter
            color: strong ? (barTap.pressed ? Qt.darker(root.accent, 1.2) : root.accent) : (barTap.pressed ? "#33333d" : "#26262d")
            height: Math.round(root.u * 2.3)
            radius: height / 2
            width: barText.implicitWidth + Math.round(root.u * 1.9) + (arrow !== 0 ? barArrow.width + Math.round(root.u * 0.4) : 0)

            DJ.PlayerIcon {
                id: barArrow

                anchors.right: parent.right
                anchors.rightMargin: Math.round(root.u * 0.9)
                anchors.verticalCenter: parent.verticalCenter
                color: root.accent
                height: Math.round(root.u * 0.9)
                name: "down"
                rotation: parent.arrow > 0 ? 180 : 0
                visible: parent.arrow !== 0
                width: height
            }
            Text {
                id: barText

                anchors.left: parent.left
                anchors.leftMargin: Math.round(root.u * 0.95)
                anchors.verticalCenter: parent.verticalCenter
                color: barButton.strong ? "#111111" : root.textMain
                font.pixelSize: Math.round(root.f * 0.85)
                font.weight: barButton.strong ? Font.DemiBold : Font.Medium
                text: barButton.label
            }
            MouseArea {
                id: barTap

                anchors.fill: parent
                onClicked: barButton.tapped()
            }
        }

        Row {
            anchors.verticalCenter: parent.verticalCenter
            height: parent.height
            spacing: Math.round(root.u * 0.6)
            visible: !root.reorderMode

            ListBarButton {
                arrow: root.sortColumn === "" ? 0 : (root.sortDescending ? -1 : 1)
                label: root.sortLabel()
                onTapped: sortMenu.open()
            }
            ListBarButton {
                label: "Reorder"
                // Only in the order of the numbers (the standard).
                visible: root.canReorder && root.sortState === "" && root.pcTracks.length > 1
                onTapped: root.startReorder()
            }
        }
        // Music player: plays the list in random order, at once.
        Rectangle {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            color: shuffleArea.pressed ? Qt.darker(root.accent, 1.2) : root.accent
            height: Math.round(root.u * 2.3)
            radius: height / 2
            visible: !root.prep && !root.reorderMode && root.pcTracks.length > 1
            width: shuffleRow.implicitWidth + Math.round(root.u * 1.9)

            Row {
                id: shuffleRow

                anchors.centerIn: parent
                spacing: Math.round(root.u * 0.4)

                DJ.PlayerIcon {
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#111111"
                    height: Math.round(root.u * 1.3)
                    name: "shuffle"
                    width: height
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#111111"
                    font.pixelSize: Math.round(root.f * 0.85)
                    font.weight: Font.DemiBold
                    text: "Shuffle"
                }
            }
            MouseArea {
                id: shuffleArea

                anchors.fill: parent
                anchors.margins: -Math.round(root.u * 0.25)
                onClicked: root.playShuffled()
            }
        }
        // The small waveforms of the rows on / off (also in the settings).
        Rectangle {
            id: waveToggle

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            border.color: root.showWaves ? root.accent : "transparent"
            border.width: Math.max(1, Math.round(root.u * 0.08))
            color: waveToggleArea.pressed ? "#33333d" : root.showWaves ? Qt.rgba(root.accent.r, root.accent.g, root.accent.b, 0.2) : "#26262d"
            height: Math.round(root.u * 2.3)
            radius: height / 2
            visible: root.prep && !root.reorderMode
            width: Math.round(root.u * 3.8)

            Row {
                anchors.centerIn: parent
                spacing: Math.max(1, Math.round(root.u * 0.14))

                Repeater {
                    model: [0.35, 0.7, 1, 0.55, 0.85, 0.4]

                    Rectangle {
                        required property real modelData

                        anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                        color: root.showWaves ? root.accent : "#9a9aa4"
                        height: Math.round(root.u * 1.15 * modelData)
                        radius: width / 2
                        width: Math.max(2, Math.round(root.u * 0.17))
                    }
                }
            }
            MouseArea {
                id: waveToggleArea

                anchors.fill: parent
                anchors.margins: -Math.round(root.u * 0.25)
                onClicked: root.toggleWaves()
            }
        }
        ListBarButton {
            anchors.left: parent.left
            label: "Cancel"
            visible: root.reorderMode
            onTapped: root.endReorder()
        }
        Text {
            anchors.centerIn: parent
            color: root.textMain
            font.pixelSize: Math.round(root.f * 0.95)
            font.weight: Font.DemiBold
            text: "Reorder"
            visible: root.reorderMode
        }
        ListBarButton {
            anchors.right: parent.right
            label: "Done"
            strong: true
            visible: root.reorderMode
            onTapped: root.finishReorder()
        }
    }

    // ---- source PC: tracks of the computer's collection ----
    ListView {
        id: pcTrackView
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        bottomMargin: root.desktop ? root.u : root.bottomRoom - root.listInset
        // While a track is moved: all rows stay (the dragged one must not go while it scrolls).
        cacheBuffer: root.reorderMode || root.reorderId !== "" ? 1000000 : Math.round(root.u * 20)
        clip: true
        interactive: !root.desktop
        // Built anew with every change of the library (also when a track is loaded): the same
        // list keeps its place.
        readonly property var rows: root.specialTab ? [] : root.historyTab ? root.historyTracks : (root.showTracks && root.pcSource ? (root.reorderMode ? root.reorderList : root.pcTracks) : [])
        property string shownKey: ""
        onRowsChanged: {
            const key = root.placeKey();
            root.setRows(pcTrackView, rows, key === shownKey);
            shownKey = key;
        }
        visible: !root.specialTab && (root.historyTab || (root.showTracks && root.pcSource))

        WheelHandler {
            enabled: root.desktop
            onWheel: event => root.wheelScroll(pcTrackView, event)
        }
        onMovementStarted: root.closeKeyboard()

        anchors {
            bottom: parent.bottom
            bottomMargin: root.barHeight + root.listInset
            left: parent.left
            leftMargin: root.sideWidth + (root.desktop ? Math.round(root.u * 0.8) : 0)
            right: parent.right
            rightMargin: root.desktop ? Math.round(root.u * 0.8) : 0
            top: root.desktop ? tableHeader.bottom : phoneListBar.bottom
            topMargin: Math.round(root.u * (root.desktop ? 0.2 : 0.5))
        }

        // History: "Clear history" above the list (a second tap confirms).
        header: Item {
            height: root.historyTab && pcTrackView.count > 0 ? Math.round(root.u * 3.2) : 0
            visible: height > 0
            width: ListView.view.width

            Rectangle {
                id: clearHistoryButton

                property bool armed: false

                color: armed ? "#5a1d24" : (clearHistoryTap.pressed ? "#2a2a32" : root.card)
                height: Math.round(root.u * 2.2)
                radius: height / 2
                width: clearHistoryText.implicitWidth + Math.round(root.u * 1.8)

                anchors {
                    right: parent.right
                    rightMargin: Math.round(root.u * 1.0)
                    verticalCenter: parent.verticalCenter
                }
                Text {
                    id: clearHistoryText

                    anchors.centerIn: parent
                    color: clearHistoryButton.armed ? "#ffb3bb" : root.textMain
                    font.pixelSize: Math.round(root.f * 0.8)
                    text: clearHistoryButton.armed ? "Really clear?" : "Clear history"
                }
                Timer {
                    id: disarm

                    interval: 3000
                    onTriggered: clearHistoryButton.armed = false
                }
                MouseArea {
                    id: clearHistoryTap

                    anchors.fill: parent
                    onClicked: {
                        if (clearHistoryButton.armed) {
                            clearHistoryButton.armed = false;
                            Mixxx.TrackNotes.clearHistory();
                        } else {
                            clearHistoryButton.armed = true;
                            disarm.restart();
                        }
                    }
                }
            }
        }
        delegate: Rectangle {
            id: pcRow

            required property int index
            required property var modelData
            readonly property bool here: modelData.url !== ""
            // While the order is changed (and in the history): the row.
            readonly property int number: root.reorderMode || !modelData.number ? index + 1 : modelData.number
            readonly property bool isCurrent: here && root.current && root.current.url === modelData.url
            readonly property bool selected: !root.desktop ? here && !!root.selection[modelData.url] : here && (root.selectedCount > 0 ? !!root.selection[modelData.url] : root.selectedUrl !== "" && root.selectedUrl === modelData.url)
            readonly property var texts: Mixxx.TrackNotes.revision >= 0 ? root.rowTexts(modelData,
                [modelData.playedAt ? root.playedText(modelData.playedAt) : "",
                 // Sorted by a date: the date is shown.
                 !root.historyTab && (root.sortColumn === "added" || root.sortColumn === "created") ? root.dateText(modelData[root.sortColumn]) : "",
                 here ? "" : (modelData.match === "ambiguous" ? "ambiguous" : "not on this device")].filter(t => t !== "").join("  ·  ")) : ["", ""]

            color: root.desktop ? root.rowColor(isCurrent, pcHover.hovered && here, index, selected)
                                : pcHandleArea.pressed ? "#34343e" : selected ? "#3a2a20" : pcTap.pressed && here ? "#24242c" : (isCurrent ? "#3a2412" : "transparent")
            height: root.tableRowHeight
            // Phone: the texts are above the waveform.
            readonly property bool strip: root.waveStrip && pcRow.here
            readonly property real textUp: strip ? -root.waveRoom / 2 : 0
            radius: root.desktop ? Math.round(root.lu * 0.3) : 0

            HoverHandler {
                id: pcHover

                cursorShape: pcRow.here ? Qt.PointingHandCursor : Qt.ArrowCursor
            }
            opacity: here || root.reorderMode ? 1 : 0.38
            width: ListView.view.width

            // Phone: the song that is loaded.
            Rectangle {
                color: root.accent
                height: parent.height
                visible: !root.desktop && pcRow.isCurrent
                width: Math.max(3, Math.round(root.u * 0.35))
            }

            // Phone: the number of the track.
            Text {
                id: pcCover

                color: pcRow.isCurrent ? root.accent : "#7e7e88"
                font.pixelSize: Math.round(root.lf * 0.74)
                font.weight: Font.Medium
                fontSizeMode: Text.HorizontalFit
                horizontalAlignment: Text.AlignLeft
                text: String(pcRow.number)
                visible: !root.desktop
                opacity: root.selecting && pcRow.here ? 0 : 1
                width: Math.round(root.lu * 1.9)

                anchors {
                    left: parent.left
                    leftMargin: Math.round(root.u * 1.0)
                    verticalCenter: parent.verticalCenter
                    verticalCenterOffset: pcRow.textUp
                }
            }
            // Phone, choosing several: a tick in place of the number.
            Rectangle {
                anchors.centerIn: pcCover
                border.color: pcRow.selected ? root.accent : "#6e6e78"
                border.width: Math.max(1, Math.round(root.lu * 0.1))
                color: pcRow.selected ? root.accent : "transparent"
                height: Math.round(root.lu * 1.5)
                radius: height / 2
                visible: root.selecting && pcRow.here
                width: height

                DJ.PlayerIcon {
                    anchors.centerIn: parent
                    color: "#111111"
                    height: Math.round(parent.height * 0.75)
                    name: "check"
                    visible: pcRow.selected
                    width: height
                }
            }
            Column {
                spacing: Math.round(root.lu * 0.1)
                visible: !root.desktop

                anchors {
                    left: pcCover.right
                    leftMargin: Math.round(root.lu * 0.5)
                    right: root.reorderMode ? pcHandle.left : pcStars.left
                    rightMargin: Math.round(root.lu * 0.6)
                    verticalCenter: parent.verticalCenter
                    verticalCenterOffset: pcRow.textUp
                }

                Text {
                    color: pcRow.isCurrent ? root.accent : root.textMain
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.lf * 0.95)
                    font.weight: Font.DemiBold
                    text: pcRow.texts[0]
                    width: parent.width
                }
                Text {
                    color: root.textDim
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.lf * 0.78)
                    text: pcRow.texts[1]
                    visible: text !== ""
                    width: parent.width
                }
            }
            // The key at the right (settings: shown infos). Matching the current track
            // (settings: matching keys): highlighted.
            Rectangle {
                id: pcKeyBadge

                readonly property string key: root.keyTextOf(pcRow.modelData)
                readonly property bool match: root.showKeys && root.currentKey !== "" && !pcRow.isCurrent && root.keysMatch(key, root.currentKey)

                color: match ? Qt.rgba(0.37, 0.83, 0.55, 0.18) : "transparent"
                height: pcKeyBadgeText.implicitHeight + Math.round(root.lu * 0.3)
                radius: Math.round(root.lu * 0.3)
                visible: root.showLib.indexOf("key") >= 0 && key !== "" && !root.desktop && !root.reorderMode
                width: visible ? Math.max(Math.round(root.lu * 2.6), pcKeyBadgeText.implicitWidth + Math.round(root.lu * 0.7)) : 0

                anchors {
                    right: parent.right
                    rightMargin: Math.round(root.lu * 0.8)
                    verticalCenter: parent.verticalCenter
                    verticalCenterOffset: pcRow.textUp
                }
                Text {
                    id: pcKeyBadgeText

                    anchors.centerIn: parent
                    color: parent.match ? "#6ee59c" : root.textDim
                    font.pixelSize: Math.round(root.lf * 0.72)
                    font.weight: parent.match ? Font.Bold : Font.Normal
                    text: root.keyShownOf(pcRow.modelData)
                }
            }
            Text {
                id: pcStars

                visible: !root.desktop && !root.reorderMode
                readonly property int n: root.showLib.indexOf("rating") < 0 ? 0 : Mixxx.TrackNotes.revision >= 0 && pcRow.here ? root.ratingOf(pcRow.modelData) : (pcRow.modelData.rating || 0)

                color: root.accent
                font.letterSpacing: Math.round(root.lf * 0.12)
                font.pixelSize: Math.round(root.lf * 0.52)
                text: n > 0 ? "★".repeat(n) : ""

                anchors {
                    right: pcKeyBadge.visible ? pcKeyBadge.left : parent.right
                    rightMargin: pcKeyBadge.visible ? Math.round(root.lu * 0.5) : Math.round(root.lu * 1.0)
                    verticalCenter: parent.verticalCenter
                    verticalCenterOffset: pcRow.textUp
                }
            }
            Loader {
                active: pcRow.strip
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Math.round(root.lu * 0.3)
                anchors.left: pcCover.right
                anchors.leftMargin: Math.round(root.lu * 0.5)
                anchors.right: parent.right
                anchors.rightMargin: Math.round(root.lu * 0.8)
                height: Math.round(root.lu * 1.3)

                sourceComponent: DJ.PlayerWave {
                    cueSize: 0.5
                    info: pcRow.modelData
                    player: root
                    rowNumber: pcRow.index
                    view: pcRow.ListView.view
                }
            }
            DJ.PlayerTableRow {
                anchors.fill: parent
                extra: pcRow.modelData.playedAt ? root.playedText(pcRow.modelData.playedAt) : ""
                here: pcRow.here
                info: pcRow.modelData
                isCurrent: pcRow.isCurrent
                number: pcRow.number
                player: root
                visible: root.desktop
            }
            // Tag view: the field under the mouse.
            Rectangle {
                readonly property string column: root.tagShown && pcHover.hovered && pcRow.here ? root.tagColumnAt(pcHover.point.position.x, pcRow.width) : ""
                readonly property var cols: column !== "" ? root.columns(pcRow.width) : null

                border.color: Qt.rgba(1, 1, 1, 0.28)
                border.width: 1
                color: "transparent"
                height: parent.height
                radius: Math.round(root.lu * 0.2)
                visible: column !== "" && column !== "rating"
                width: cols ? cols[column] : 0
                x: cols ? cols[column + "X"] : 0
            }
            TapHandler {
                id: pcTap

                // Computer: Ctrl / Shift choose several (below).
                acceptedModifiers: root.multiSelect ? Qt.NoModifier : Qt.KeyboardModifierMask
                enabled: pcRow.here && !root.reorderMode
                onTapped: eventPoint => {
                    if (root.selecting) {
                        root.toggleSelect(pcRow.modelData, pcRow.modelData.url);
                        return;
                    }
                    root.clearSelection();
                    if (root.desktop) {
                        root.selectedUrl = pcRow.modelData.url;
                        root.selectedIndex = pcRow.index;
                        const column = root.tagShown ? root.tagColumnAt(eventPoint.position.x, pcRow.width) : "";
                        if (column !== "" && column !== "rating")
                            tagEditor.edit(pcRow.index, column);
                    } else if (pcRow.isCurrent)
                        root.nowPlayingOpen = true;
                    else
                        root.playPc(pcRow.index);
                }
                onDoubleTapped: eventPoint => {
                    // (Tag view: only the number loads the song, the fields are for editing.)
                    if (!root.desktop || (root.tagShown && root.tagColumnAt(eventPoint.position.x, pcRow.width) !== ""))
                        return;
                    if (pcRow.isCurrent)
                        root.nowPlayingOpen = true;
                    else
                        root.playPc(pcRow.index);
                }
                longPressThreshold: root.desktop ? 0.8 : 0.3
                onLongPressed: {
                    if (root.desktop)
                        trackMenu.openFor(pcRow.modelData, pcRow.modelData.url);
                    else
                        root.toggleSelect(pcRow.modelData, pcRow.modelData.url);
                }
            }
            TapHandler {
                acceptedModifiers: Qt.ControlModifier
                enabled: root.multiSelect && pcRow.here && !root.reorderMode
                onTapped: root.selectRow(pcRow.index, false, true)
            }
            TapHandler {
                acceptedModifiers: Qt.ShiftModifier
                enabled: root.multiSelect && pcRow.here && !root.reorderMode
                onTapped: root.selectRow(pcRow.index, true, false)
            }
            Component.onDestruction: {
                if (pcDrag.active || pcHandleArea.pressed)
                    root.dragCancel();
            }
            // Phone, "Reorder": the handle to drag the track (none for files only the phone has,
            // they stay at the end).
            Item {
                id: pcHandle

                anchors.right: parent.right
                height: parent.height
                visible: root.reorderMode && !String(pcRow.modelData.id).startsWith("ph:")
                width: Math.round(root.lu * 3.6)

                Column {
                    anchors.centerIn: parent
                    spacing: Math.round(root.lu * 0.28)

                    Repeater {
                        model: 3

                        Rectangle {
                            color: pcHandleArea.pressed ? root.accent : "#9a9aa4"
                            height: Math.max(2, Math.round(root.lu * 0.14))
                            radius: height / 2
                            width: Math.round(root.lu * 1.4)
                        }
                    }
                }
                MouseArea {
                    id: pcHandleArea

                    anchors.fill: parent
                    preventStealing: true
                    onCanceled: root.dragCancel()
                    onPositionChanged: mouse => root.handleMove(mapToItem(null, mouse.x, mouse.y))
                    onPressed: mouse => {
                        root.handleBegin(pcRow.index, pcRow.texts[0]);
                        root.handleMove(mapToItem(null, mouse.x, mouse.y));
                    }
                    onReleased: root.handleEnd()
                }
            }
            DragHandler {
                id: pcDrag

                acceptedButtons: Qt.LeftButton
                enabled: root.desktop && pcRow.here
                target: null
                onActiveChanged: {
                    if (active) {
                        // A chosen row: all the chosen ones, another one: only that.
                        if (!root.selection[pcRow.modelData.url]) {
                            root.clearSelection();
                            root.selectedUrl = pcRow.modelData.url;
                        }
                        root.reorderBegin(pcRow.index, pcRow.modelData);
                        root.dragBegin(pcRow.texts[0], root.chosenTracks(pcRow.modelData, pcRow.modelData.url));
                    } else {
                        root.dragEnd(pcRow.modelData, pcRow.modelData.url);
                    }
                }
                onCentroidChanged: {
                    if (active)
                        root.dragMove(centroid.scenePosition);
                }
            }
            MouseArea {
                acceptedButtons: Qt.RightButton
                anchors.fill: parent
                enabled: pcRow.here
                onClicked: mouse => trackMenu.openFor(pcRow.modelData, pcRow.modelData.url, parent, mouse.x, mouse.y)
            }
        }

        Text {
            anchors.centerIn: parent
            color: root.textDim
            font.pixelSize: Math.round(root.lf * 0.9)
            text: root.searchOpen ? "Nothing found" : root.historyTab ? "Nothing played yet"
                : (root.sideTree && root.tab === "playlists" ? (root.pcPlaylist === "" ? "Choose a playlist or folder on the left" : "No tracks in it") : "No tracks on this device")
            visible: pcTrackView.count === 0
        }
    }

    // ================= the queue =================
    ListView {
        id: queueView
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        bottomMargin: root.desktop ? root.u : root.bottomRoom - root.listInset
        clip: true
        interactive: !root.desktop
        model: root.queueTab ? root.queueShown : []
        visible: root.queueTab

        anchors {
            bottom: parent.bottom
            bottomMargin: root.barHeight + root.listInset
            left: parent.left
            leftMargin: root.sideWidth + (root.desktop ? Math.round(root.u * 0.8) : 0)
            right: parent.right
            rightMargin: root.desktop ? Math.round(root.u * 0.8) : 0
            top: root.desktop ? crumbBar.bottom : crumbBar.bottom
            topMargin: Math.round(root.u * (root.desktop ? 0.6 : 0.5))
        }

        onVisibleChanged: {
            if (visible)
                Qt.callLater(() => queueView.positionViewAtBeginning());
        }

        WheelHandler {
            enabled: root.desktop
            onWheel: event => root.wheelScroll(queueView, event)
        }
        header: Item {
            height: Math.round(root.u * 3.2)
            width: ListView.view.width

            Text {
                anchors.left: parent.left
                anchors.leftMargin: Math.round(root.u * 0.8)
                anchors.verticalCenter: parent.verticalCenter
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.85)
                text: root.desktop ? root.queueShown.length + (root.queueShown.length === 1 ? " track in the queue" : " tracks in the queue")
                    : (root.queueShown.length > 0 ? "Swipe left to remove" : "")
            }
            Rectangle {
                color: clearQueueTap.pressed ? "#2a2a32" : root.card
                height: Math.round(root.u * 2.2)
                radius: height / 2
                visible: root.queueShown.length > 0
                width: clearQueueText.implicitWidth + Math.round(root.u * 1.8)

                anchors {
                    right: parent.right
                    rightMargin: Math.round(root.u * 0.8)
                    verticalCenter: parent.verticalCenter
                }
                Text {
                    id: clearQueueText

                    anchors.centerIn: parent
                    color: root.textMain
                    font.pixelSize: Math.round(root.f * 0.8)
                    text: root.desktop ? "Clear" : "Clear queue"
                }
                MouseArea {
                    id: clearQueueTap

                    anchors.fill: parent
                    onClicked: root.queueChange("Queue cleared", () => root.clearQueueAhead())
                }
            }
        }
        delegate: Rectangle {
            id: queueRow

            required property int index
            required property var modelData
            // Only what is still to come.
            readonly property int qi: index + root.queueStart
            readonly property bool isCurrent: qi === root.queueIndex
            readonly property bool past: false

            color: root.desktop ? root.rowColor(isCurrent, queueHover.hovered, index, false) : (isCurrent ? "#3a2412" : "transparent")
            height: Math.round(root.lu * (root.desktop ? 2.4 : 3.4) * shrink)
            clip: !root.desktop
            // Phone: swiped to the left it goes (the row closes, then it leaves the queue).
            property real slideX: 0
            property real shrink: 1
            opacity: past ? 0.45 : 1
            radius: root.desktop ? Math.round(root.lu * 0.3) : 0
            width: ListView.view.width

            HoverHandler {
                id: queueHover

                cursorShape: Qt.PointingHandCursor
            }
            Rectangle {
                anchors.right: parent.right
                color: -queueRow.slideX > queueRow.width * 0.3 ? "#c8323c" : "#5a2329"
                height: parent.height
                visible: queueRow.slideX < 0
                width: -queueRow.slideX

                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: root.u
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#ffffff"
                    font.pixelSize: Math.round(root.lf * 0.82)
                    font.weight: Font.DemiBold
                    text: "Remove"
                    visible: parent.width > implicitWidth + root.u * 1.5
                }
            }
            Item {
                height: parent.height
                width: parent.width
                x: queueRow.slideX

                Text {
                    id: queueNumber

                    anchors.left: parent.left
                    // Phone: like the numbers of the library.
                    anchors.leftMargin: root.desktop ? 0 : Math.round(root.u * 1.0)
                    anchors.verticalCenter: parent.verticalCenter
                    color: queueRow.isCurrent ? root.accent : "#6e6e78"
                    font.pixelSize: Math.round(root.lf * (root.desktop ? 0.78 : 0.74))
                    horizontalAlignment: root.desktop ? Text.AlignRight : Text.AlignLeft
                    text: String(queueRow.index + 1)
                    width: Math.round(root.lu * (root.desktop ? 3.2 : 1.9))
                }
                DJ.PlayerIcon {
                    anchors.left: root.desktop ? undefined : queueNumber.left
                    anchors.right: root.desktop ? queueNumber.right : undefined
                    anchors.verticalCenter: parent.verticalCenter
                    color: root.accent
                    height: Math.round(root.lf * 0.85)
                    name: root.playing ? "play" : "pause"
                    visible: queueRow.isCurrent
                    width: height
                }
                Text {
                    anchors.left: queueNumber.right
                    anchors.leftMargin: Math.round(root.lu * (root.desktop ? 0.8 : 0.5))
                    anchors.right: root.desktop ? queueRemove.left : parent.right
                    anchors.rightMargin: Math.round(root.lu * 0.5)
                    anchors.verticalCenter: parent.verticalCenter
                    color: queueRow.isCurrent ? root.accent : root.textMain
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.lf * 0.82)
                    font.weight: queueRow.isCurrent ? Font.DemiBold : Font.Normal
                    text: root.fieldOf(queueRow.modelData.info, "title") + (root.fieldOf(queueRow.modelData.info, "artist") !== "" ? "   ·   " + root.fieldOf(queueRow.modelData.info, "artist") : "")
                }
                Text {
                    id: queueRemove

                    anchors.right: parent.right
                    anchors.rightMargin: Math.round(root.lu * 0.8)
                    anchors.verticalCenter: parent.verticalCenter
                    color: removeTap.containsMouse ? "#ff6b6b" : "#8a8a94"
                    font.pixelSize: Math.round(root.lf * 0.9)
                    text: "✕"
                    visible: root.desktop && !queueRow.isCurrent

                    MouseArea {
                        id: removeTap

                        anchors.fill: parent
                        anchors.margins: -Math.round(root.lu * 0.5)
                        hoverEnabled: true
                        onClicked: root.queueChange("Removed from the queue", () => root.removeFromQueue(queueRow.qi))
                    }
                }
            }
            DragHandler {
                id: queueSwipe

                enabled: !root.desktop && !queueRow.isCurrent && !queueGone.running
                target: null
                xAxis.enabled: true
                yAxis.enabled: false

                onActiveChanged: {
                    if (active)
                        return;
                    if (-queueRow.slideX > queueRow.width * 0.3)
                        queueGone.start();
                    else
                        queueBack.start();
                }
                onTranslationChanged: {
                    if (active)
                        queueRow.slideX = Math.min(0, translation.x);
                }
            }
            NumberAnimation {
                id: queueBack

                duration: 140
                easing.type: Easing.OutCubic
                property: "slideX"
                target: queueRow
                to: 0
            }
            SequentialAnimation {
                id: queueGone

                onFinished: root.queueChange("Removed from the queue", () => root.removeFromQueue(queueRow.qi))

                NumberAnimation {
                    duration: 130
                    easing.type: Easing.OutCubic
                    property: "slideX"
                    target: queueRow
                    to: -queueRow.width
                }
                NumberAnimation {
                    duration: 120
                    property: "shrink"
                    target: queueRow
                    to: 0
                }
            }
            TapHandler {
                onTapped: {
                    if (!root.desktop && !queueRow.isCurrent) {
                        root.playQueued(queueRow.qi);
                    }
                }
                onDoubleTapped: {
                    if (root.desktop && !queueRow.isCurrent) {
                        root.playQueued(queueRow.qi);
                    }
                }
            }
        }
        Text {
            anchors.centerIn: parent
            color: root.textDim
            font.pixelSize: Math.round(root.lf * 0.9)
            text: root.desktop ? "The queue is empty. Drag a track onto the player bar, or use “Add to queue”."
                : "The queue is empty. Hold a track to add it."
            visible: root.queueShown.length === 0
        }
    }

    // ================= library check (computer) =================
    Item {
        id: checkView
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked
        visible: root.checkTab

        readonly property var shown: root.checkLists[root.checkKind] || []
        // A box to tick, then title, artist and (the most room) the path.
        readonly property var cols: {
            const w = checkList.width;
            // Phone: a wider box (it is tapped with a finger).
            const b = Math.round(root.lu * (root.desktop ? 2.2 : 3.0));
            const t = Math.round((w - b) * 0.25);
            const a = Math.round((w - b) * 0.17);
            return { box: b, title: t, artist: a, path: Math.max(0, w - b - t - a) };
        }

        anchors {
            bottom: parent.bottom
            bottomMargin: root.barHeight + root.listInset
            left: parent.left
            leftMargin: root.sideWidth + Math.round(root.u * 0.8)
            right: parent.right
            rightMargin: Math.round(root.u * 0.8)
            top: crumbBar.bottom
            topMargin: Math.round(root.u * 0.6)
        }

        // The three lists, like the tabs of the library.
        Flow {
            id: checkKinds

            spacing: Math.round(root.u * 0.45)
            width: parent.width - Math.round(root.u * 0.4)
            x: Math.round(root.u * 0.4)

            Repeater {
                model: root.desktop ? [{ id: "missing", t: "Missing files" }, { id: "outside", t: "Outside the music folders" }, { id: "own", t: "Not in rekordbox" }, { id: "dupes", t: "Duplicates" }, { id: "removed", t: "Removed from FLXXX3" }]
                                    : [{ id: "missing", t: "Not on this " + root.deviceName().toLowerCase() }, { id: "own", t: "Not on the PC" }, { id: "dupes", t: "Duplicates" }, { id: "removed", t: "Removed from FLXXX3" }]

                Rectangle {
                    id: kindChip

                    required property var modelData
                    readonly property bool active: root.checkKind === modelData.id

                    color: active ? root.accent : (kindHover.hovered ? Qt.rgba(1, 1, 1, 0.12) : root.card)
                    height: Math.round(root.u * 2.1)
                    radius: height / 2
                    width: kindRow.implicitWidth + Math.round(root.u * 1.6)

                    Row {
                        id: kindRow

                        anchors.centerIn: parent
                        spacing: Math.round(root.u * 0.5)

                        Text {
                            color: kindChip.active ? "#111111" : root.textMain
                            font.pixelSize: Math.round(root.f * 0.78)
                            font.weight: kindChip.active ? Font.DemiBold : Font.Normal
                            text: kindChip.modelData.t
                        }
                        Text {
                            color: kindChip.active ? "#111111" : root.textDim
                            font.pixelSize: Math.round(root.f * 0.78)
                            text: kindChip.modelData.id === "dupes" ? root.dupeGroups : (root.checkLists[kindChip.modelData.id] || []).length
                        }
                    }
                    HoverHandler {
                        id: kindHover

                        cursorShape: Qt.PointingHandCursor
                    }
                    MouseArea {
                        anchors.fill: parent
                        // Tapped again: back to the top of the list.
                        onClicked: {
                            if (kindChip.active)
                                checkList.positionViewAtBeginning();
                            else
                                root.checkKind = kindChip.modelData.id;
                        }
                    }
                }
            }
        }
        Text {
            id: checkHint

            color: root.textDim
            font.pixelSize: Math.round(root.f * 0.72)
            text: !root.desktop ? (root.checkKind === "missing" ? "Tracks of the PC that are not on this " + root.deviceName().toLowerCase() + " (or not found). Copy them into a music folder to have them here."
                                  : root.checkKind === "removed" ? "Taken out of FLXXX3, but the file is still on this " + root.deviceName().toLowerCase() + "."
                                  : root.checkKind === "own" ? "Files of your music folders the PC does not know (or not since the last Connect to PC)."
                                  : "Tracks that are on this " + root.deviceName().toLowerCase() + " more than once: the same file name or the same artist and title. Orange: the PC knows the file.")
                                  + (root.checkKind === "missing" ? "   Tap: the whole path." : root.checkKind === "removed" ? "   Box: tick.  Tap: the whole path.  Hold: play, put back." : "   Box: tick.  Tap: the whole path.  Hold: play, delete.")
                : (root.checkKind === "missing" ? "rekordbox knows these tracks, but the file is not on the disk any more. They can be deleted from rekordbox."
                : root.checkKind === "outside" ? "In rekordbox and on the disk, but outside your music folders: they show only in playlists."
                : root.checkKind === "removed" ? "Taken out of FLXXX3, but the file is still on the disk. Put back: in the library again (files outside your music folders: in the playlists)."
                : root.checkKind === "own" ? "In your music folders, but not in rekordbox: FLXXX3 analyses them itself. Orange: a copy of a file rekordbox has in another folder."
                : "Tracks that are in your music folders more than once: the same file name or the same artist and title. Orange: the file is in rekordbox.")
                + (root.checkKind === "missing" ? "   Click: tick.  Double click: open the folder.  Right click: more."
                                                : "   Click: tick.  Double click: play.  Right click: more.")
            width: parent.width
            wrapMode: Text.Wrap
            x: Math.round(root.u * 0.4)

            anchors.top: checkKinds.bottom
            anchors.topMargin: Math.round(root.u * 0.7)
        }
        // Tick all / none, delete the ticked ones.
        Row {
            id: checkTools

            spacing: Math.round(root.u * 0.45)
            x: Math.round(root.u * 0.4)
            // Phone: tracks that are not here cannot be deleted from here.
            visible: checkView.shown.length > 0 && (root.desktop || root.checkKind !== "missing")

            anchors.top: checkHint.bottom
            anchors.topMargin: Math.round(root.u * 0.6)

            ToolChip {
                text: "Select all"
                onClicked: root.checkSelectAll()
            }
            ToolChip {
                text: "Select none"
                visible: root.checkSelCount > 0
                onClicked: root.checkSel = {}
            }
            ToolChip {
                text: "Put back " + root.checkSelCount
                visible: root.checkSelCount > 0 && root.checkKind === "removed"
                onClicked: root.checkPutBack(root.checkSelected())
            }
            ToolChip {
                danger: true
                text: (root.checkKind === "missing" ? "Delete " : "Remove ") + root.checkSelCount + " …"
                visible: root.checkSelCount > 0 && root.checkKind !== "removed"
                onClicked: root.checkDelete(root.checkSelected())
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.75)
                leftPadding: Math.round(root.u * 0.3)
                text: root.checkSelCount + " selected"
                visible: root.checkSelCount > 0
            }
        }
        // Column names, like the track table.
        Item {
            id: checkHeader

            height: root.desktop ? Math.round(root.lu * 2.2) : 0
            visible: root.desktop
            width: checkList.width

            anchors.top: checkTools.visible ? checkTools.bottom : checkHint.bottom
            anchors.topMargin: Math.round(root.u * 0.6)

            Repeater {
                model: [{ t: "TITLE", k: "title", x: 0 }, { t: "ARTIST", k: "artist", x: 1 }, { t: "PATH", k: "path", x: 2 }]

                Text {
                    required property var modelData

                    anchors.verticalCenter: parent.verticalCenter
                    color: "#8a8a94"
                    font.letterSpacing: 0.6
                    font.pixelSize: Math.round(root.lf * 0.68)
                    leftPadding: Math.round(root.u * 0.6)
                    text: modelData.t
                    x: checkView.cols.box + (modelData.x === 0 ? 0 : (modelData.x === 1 ? checkView.cols.title : checkView.cols.title + checkView.cols.artist))
                }
            }
            Rectangle {
                anchors.bottom: parent.bottom
                color: Qt.rgba(1, 1, 1, 0.08)
                height: 1
                width: parent.width
            }
        }
        ListView {
            id: checkList

            bottomMargin: root.desktop ? root.u : root.bottomRoom - root.listInset
            clip: true
            // Phone: scrolls by touch; computer: wheel and scroll bar.
            interactive: !root.desktop
            model: checkView.shown

            anchors {
                bottom: parent.bottom
                left: parent.left
                right: parent.right
                top: checkHeader.bottom
                topMargin: Math.round(root.u * 0.2)
            }

            WheelHandler {
                onWheel: event => root.wheelScroll(checkList, event)
            }
            delegate: Rectangle {
                id: checkRow

                required property int index
                required property var modelData

                // A copy of a rekordbox track (same file name, other folder): a second line says where.
                readonly property string other: modelData.rekordboxPath || ""
                // Duplicates: a line for the track, then one per file.
                readonly property bool isGroup: modelData.type === "group"
                readonly property bool isFile: modelData.type === "file"
                readonly property bool ticked: !isGroup && !!root.checkSel[root.checkKey(modelData)]
                // Phone: tracks that are not here can only be looked at.
                readonly property bool canTick: !isGroup && (root.desktop || root.checkKind !== "missing")
                // Phone: two lines (title and artist, then the path).
                readonly property bool twoLines: !root.desktop

                color: isGroup ? Qt.rgba(1, 1, 1, 0.07) : root.rowColor(false, checkHover.hovered, index, ticked)
                height: Math.round(root.lu * (twoLines ? (other !== "" ? 4.4 : 3.6) : (other !== "" ? 3.6 : 2.4)))
                radius: Math.round(root.lu * 0.3)
                width: ListView.view.width

                HoverHandler {
                    id: checkHover

                    cursorShape: checkRow.isGroup ? Qt.ArrowCursor : Qt.PointingHandCursor
                }
                // The box to tick.
                Rectangle {
                    border.color: checkRow.ticked ? root.accent : Qt.rgba(1, 1, 1, 0.35)
                    border.width: 1
                    color: checkRow.ticked ? root.accent : "transparent"
                    height: Math.round(root.lu * 1.05)
                    radius: Math.round(height * 0.22)
                    visible: checkRow.canTick
                    width: height
                    x: Math.round((checkView.cols.box - width) / 2) + (checkRow.isFile ? Math.round(root.u * 0.5) : 0)

                    anchors.verticalCenter: parent.verticalCenter

                    Text {
                        anchors.centerIn: parent
                        color: "#111111"
                        font.pixelSize: Math.round(parent.height * 0.8)
                        font.weight: Font.Bold
                        text: "✓"
                        visible: checkRow.ticked
                    }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.verticalCenterOffset: checkRow.twoLines && !checkRow.isFile ? -Math.round(root.lu * 0.6) : 0
                    color: checkRow.isFile ? (checkRow.modelData.rekordbox ? root.accent : root.textDim) : "#f2f2f5"
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.lf * (checkRow.isFile ? 0.72 : 0.78))
                    font.weight: checkRow.isGroup ? Font.DemiBold : Font.Normal
                    leftPadding: Math.round(root.u * (checkRow.isFile ? 1.2 : 0.6))
                    rightPadding: Math.round(root.u * 0.5)
                    text: checkRow.isFile ? (checkRow.modelData.rekordbox ? (root.desktop ? "in rekordbox" : "the PC knows it") : "only in the folder") + "  ·  " + (checkRow.modelData.size / 1048576).toFixed(1) + " MB"
                                          : (checkRow.modelData.title || "") + (checkRow.twoLines && checkRow.modelData.artist ? "  ·  " + checkRow.modelData.artist : "")
                    width: checkRow.twoLines ? (checkRow.isFile ? checkView.cols.title + checkView.cols.artist : checkRow.width - x) : checkView.cols.title + (checkRow.isGroup ? checkView.cols.box : 0)
                    x: checkRow.isGroup ? 0 : checkView.cols.box
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#a6a6b0"
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.lf * 0.78)
                    leftPadding: Math.round(root.u * 0.6)
                    rightPadding: Math.round(root.u * 0.5)
                    text: checkRow.isFile ? "" : (checkRow.modelData.artist || "")
                    visible: !checkRow.twoLines
                    width: checkView.cols.artist
                    x: checkView.cols.box + checkView.cols.title
                }
                Column {
                    id: pathColumn

                    anchors.verticalCenter: parent.verticalCenter
                    anchors.verticalCenterOffset: checkRow.twoLines && !checkRow.isFile ? Math.round(root.lu * (checkRow.other !== "" ? 0.9 : 0.6)) : 0
                    spacing: Math.round(root.lu * 0.15)
                    width: checkRow.twoLines && !checkRow.isFile ? checkRow.width - x : checkView.cols.path
                    x: checkRow.twoLines && !checkRow.isFile ? (checkRow.isGroup ? 0 : checkView.cols.box) : checkView.cols.box + checkView.cols.title + checkView.cols.artist

                    Text {
                        id: pathText

                        color: "#8c8c96"
                        elide: Text.ElideMiddle
                        font.pixelSize: Math.round(root.lf * 0.72)
                        leftPadding: Math.round(root.u * 0.6)
                        rightPadding: Math.round(root.u * 0.5)
                        text: checkRow.isGroup ? checkRow.modelData.count + " files" : (checkRow.modelData.path || "")
                        width: parent.width
                    }
                    Text {
                        color: root.accent
                        elide: Text.ElideMiddle
                        font.pixelSize: Math.round(root.lf * 0.68)
                        leftPadding: Math.round(root.u * 0.6)
                        rightPadding: Math.round(root.u * 0.5)
                        text: "Copy – rekordbox uses the one in " + checkRow.other.substring(0, checkRow.other.lastIndexOf("\\"))
                        visible: checkRow.other !== ""
                        width: parent.width
                    }
                }
                // The whole path when it does not fit.
                readonly property string pathHint: (checkRow.modelData.path || "") + (checkRow.other !== "" ? "\nrekordbox: " + checkRow.other : "")
                readonly property bool pathHintWanted: root.desktop && checkHover.hovered && !checkRow.isGroup && !root.popupOpen && (pathText.truncated || checkRow.other !== "")
                onPathHintWantedChanged: pathHintWanted ? root.hint.showFor(checkRow, pathHint) : root.hint.hideFor(checkRow)
                TapHandler {
                    acceptedButtons: Qt.LeftButton
                    onDoubleTapped: {
                        if (checkRow.isGroup || !root.desktop)
                            return;
                        // The first click of it ticked the row: undo that.
                        root.checkToggle(checkRow.modelData);
                        if (root.checkKind === "missing")
                            Mixxx.PcSync.revealFile(checkRow.modelData.path);
                        else
                            root.playCheck(checkRow.modelData);
                    }
                    onSingleTapped: eventPoint => {
                        // Phone: the box ticks, the rest of the row shows the whole path (in
                        // the duplicates the whole row ticks: the path is on the row already).
                        if (!root.desktop && !checkRow.isGroup && root.checkKind !== "dupes" && !(checkRow.canTick && eventPoint.position.x < checkView.cols.box + root.u * (checkRow.isFile ? 0.9 : 0.4))) {
                            checkDetails.openFor(checkRow.modelData);
                            return;
                        }
                        if (checkRow.canTick)
                            root.checkToggle(checkRow.modelData);
                    }
                    // Phone: holding a row opens its menu.
                    onLongPressed: {
                        if (!root.desktop && checkRow.canTick)
                            checkMenu.openFor(checkRow.modelData, null, 0, 0);
                    }
                }
                // Drag onto the player bar: loaded (nothing loaded) or into the queue.
                DragHandler {
                    acceptedButtons: Qt.LeftButton
                    enabled: root.desktop && !checkRow.isGroup && root.checkKind !== "missing" && !!checkRow.modelData.path
                    target: null
                    onActiveChanged: {
                        const info = root.checkInfo(checkRow.modelData);
                        if (active)
                            root.dragBegin(info.title);
                        else
                            root.dragEnd(info, info.url);
                    }
                    onCentroidChanged: {
                        if (active)
                            root.dragMove(centroid.scenePosition);
                    }
                }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: eventPoint => {
                        if (!checkRow.isGroup)
                            checkMenu.openFor(checkRow.modelData, checkRow, eventPoint.position.x, eventPoint.position.y);
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                color: root.textDim
                font.pixelSize: Math.round(root.lf * 0.9)
                text: !root.desktop && Mixxx.PcSync.trackCount === 0 && root.checkKind !== "dupes" && root.checkKind !== "removed" ? "Connect to PC first: then FLXXX3 knows the tracks of the PC."
                    : !root.desktop ? (root.checkKind === "removed" ? "No track was removed." : root.checkKind === "missing" ? "All tracks of the PC are here." : root.checkKind === "own" ? "The PC knows every file here." : "No track is there twice.")
                    : root.checkKind === "removed" ? "No track was removed." : root.checkKind === "missing" ? "No file is missing." : (root.checkKind === "outside" ? "All rekordbox tracks are in your music folders." : root.checkKind === "own" ? "Every track of your music folders is in rekordbox." : "No track is there twice.")
                visible: checkList.count === 0
            }
        }
        LibScroll {
            view: checkList
        }
    }

    // Computer: a bar at the right of a list, to drag (the list itself does not scroll by dragging).
    component LibScroll: ScrollBar {
        id: libBar

        required property Flickable view

        enabled: !root.libraryBlocked
        minimumSize: 0.06
        opacity: root.libraryCovered ? 0 : 1
        orientation: Qt.Vertical
        policy: ScrollBar.AlwaysOn
        position: view.visibleArea.yPosition
        size: view.visibleArea.heightRatio
        // Phone: only shows where you are (over the edge of the list).
        interactive: root.desktop
        visible: view.visible && size < (root.desktop ? 0.999 : 0.8) && (root.desktop || (!root.reorderMode && view.height > root.u * 6))
        width: Math.round(root.u * (root.desktop ? 0.6 : 0.4))

        anchors {
            bottom: view.bottom
            left: view.right
            leftMargin: root.desktop ? Math.round(root.u * 0.1) : -libBar.width - Math.round(root.u * 0.1)
            top: view.top
        }
        background: Rectangle {
            color: Qt.rgba(1, 1, 1, root.desktop ? 0.05 : 0.08)
            radius: width / 2
        }
        contentItem: Rectangle {
            color: libBar.pressed || !root.desktop ? root.accent : (libBar.hovered ? Qt.rgba(1, 1, 1, 0.55) : Qt.rgba(1, 1, 1, 0.32))
            implicitWidth: Math.round(root.u * 0.6)
            radius: width / 2
        }
        onPositionChanged: if (pressed) libBar.view.contentY = libBar.view.originY - libBar.view.topMargin + position * (libBar.view.contentHeight + libBar.view.topMargin + libBar.view.bottomMargin)
    }
    LibScroll {
        view: entryView
    }
    LibScroll {
        view: trackView
    }
    LibScroll {
        view: pcTrackView
    }
    LibScroll {
        view: queueView
    }

    // Where the dragged track goes in the playlist.
    Rectangle {
        color: root.accent
        height: Math.max(2, Math.round(root.u * 0.14))
        radius: height / 2
        visible: root.dragging && root.dropIndex >= 0
        width: pcTrackView.width
        x: pcTrackView.x
        y: Math.max(pcTrackView.y, Math.min(pcTrackView.y + pcTrackView.height - height,
            pcTrackView.y + pcTrackView.originY + root.dropIndex * root.tableRowHeight - pcTrackView.contentY - height / 2))
        z: 490
    }

    // The track that is being dragged.
    Rectangle {
        color: "#cc26262e"
        height: Math.round(root.u * 2.2)
        radius: Math.round(root.u * 0.4)
        visible: root.dragging
        width: root.desktop ? ghostText.implicitWidth + Math.round(root.u * 1.4)
                            : Math.min(ghostText.implicitWidth + Math.round(root.u * 1.4), root.width - Math.round(root.u * 5))
        // Phone: left above the finger.
        x: root.desktop ? root.dragPoint.x + Math.round(root.u * 0.8) : Math.round(root.u * 1.0)
        y: root.desktop ? root.dragPoint.y + Math.round(root.u * 0.4) : root.dragPoint.y - Math.round(root.u * 3.2)
        z: 500

        border.color: root.accent
        border.width: 1
        Text {
            id: ghostText

            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width - Math.round(root.u * 1.0))
            color: "#ffffff"
            elide: Text.ElideRight
            font.pixelSize: Math.round(root.f * 0.8)
            text: root.dragLabel + (root.dragHint !== "" && !root.dragOverBar && !root.dragOverSide ? "   (" + root.dragHint + ")" : "")
        }
    }

    // ================= reading music folders: progress =================
    // The scanner does not know the total in advance: a running bar, the number of new
    // tracks read so far and the current file.
    Rectangle {
        id: scanCard
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        property int count: 0
        property string file: ""
        // The scan at the start is running: the card shows only when it finds new songs.
        property bool startScan: false

        Component.onCompleted: startScan = Mixxx.Library.libraryScanActive

        color: "#26262e"
        height: Math.round(root.u * 4.2)
        radius: Math.round(root.u * 0.7)
        visible: Mixxx.Library.libraryScanActive && !root.nowPlayingOpen && (!startScan || count > 0)
        z: 5

        anchors {
            bottom: root.desktop ? desktopBar.top : (root.selecting ? selectBar.top : miniPlayer.visible ? miniPlayer.top : parent.bottom)
            bottomMargin: Math.round(root.u * 0.6)
            left: parent.left
            leftMargin: root.sideWidth + Math.round(root.u * 0.5)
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
                text: "Scanning music …" + (scanCard.count > 0 ? "  " + scanCard.count + " new tracks" : "")
            }
            Text {
                color: root.textDim
                elide: Text.ElideMiddle
                font.pixelSize: Math.round(root.f * 0.75)
                text: scanCard.file !== "" ? scanCard.file : "Searching folders"
                width: parent.width
            }
        }
        Text {
            id: cancelScan

            color: cancelArea.pressed ? root.textMain : root.textDim
            font.pixelSize: Math.round(root.f * 0.85)
            text: Mixxx.Library.scanner.cancelling ? "Cancelling …" : "Cancel"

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

    // ================= the queue: taking it back =================
    Rectangle {
        border.color: Qt.rgba(1, 1, 1, 0.12)
        border.width: 1
        color: "#2c2c35"
        enabled: !root.libraryBlocked
        height: Math.round(root.u * 2.8)
        radius: Math.round(root.u * 0.6)
        visible: root.queueUndo !== null && root.queueTab && !root.nowPlayingOpen && !root.queueDone
        width: undoLabel.implicitWidth + undoButton.implicitWidth
        z: 7

        anchors {
            bottom: parent.bottom
            bottomMargin: root.desktop ? root.barHeight + root.u : root.bottomRoom
            horizontalCenter: parent.horizontalCenter
        }
        MouseArea {
            anchors.fill: parent
        }
        Text {
            id: undoLabel

            anchors.verticalCenter: parent.verticalCenter
            color: root.textMain
            font.pixelSize: Math.round(root.f * 0.85)
            leftPadding: Math.round(root.u * 1.2)
            text: root.queueUndo ? root.queueUndo.text : ""
        }
        Text {
            id: undoButton

            anchors.left: undoLabel.right
            color: root.accent
            font.pixelSize: Math.round(root.f * 0.85)
            font.weight: Font.Bold
            height: parent.height
            leftPadding: Math.round(root.u * 1.4)
            rightPadding: Math.round(root.u * 1.2)
            text: "Undo"
            verticalAlignment: Text.AlignVCenter

            MouseArea {
                anchors.fill: parent
                onClicked: root.undoQueueChange()
            }
        }
    }

    // ================= phone: the chosen tracks =================
    // In place of the mini player: how many, all, and what to do with them.
    Rectangle {
        id: selectBar

        // Only looked up while it is there.
        readonly property var tracks: root.selecting ? root.selectedTracks() : []
        readonly property var ids: root.playlistIdsOf(tracks)
        readonly property var actions: {
            const list = [{ id: "next", t: "Play next", icon: "next" }, { id: "queue", t: "Queue", icon: "list" }];
            if (Mixxx.PcSync.playlistsEditable && selectBar.ids.length > 0) {
                list.push({ id: "playlist", t: "Add to playlist", icon: "plus" });
                if (root.editablePlaylist !== "")
                    list.push({ id: "remove", t: "Remove", icon: "minus", danger: true });
            }
            if (selectBar.tracks.length === 1)
                list.push({ id: "edit", t: "Edit info", icon: "edit" });
            if (root.tagUrlsOf(selectBar.tracks).length > 0)
                list.push({ id: "tags", t: "Read tags", icon: "sync" });
            return list;
        }
        function run(id) {
            const tracks = selectBar.tracks;
            const ids = selectBar.ids;
            if (tracks.length === 0)
                return;
            const title = tracks.length > 1 ? tracks.length + " tracks" : tracks[0].title || "";
            if (id === "remove") {
                root.removeFromOpenPlaylist(tracks);
                return;
            }
            root.clearSelection();
            if (id === "next" || id === "queue")
                root.queueTracks(tracks, id === "next");
            else if (id === "playlist")
                playlistPicker.openFor(ids, title);
            else if (id === "edit")
                infoDialog.openFor(tracks[0], tracks[0].url);
            else if (id === "tags")
                root.readTags(tracks);
        }

        color: "#26262e"
        enabled: !root.libraryBlocked
        height: selectHead.height + selectActions.height + Math.round(root.u * 0.5) + root.navInset
        topLeftRadius: Math.round(root.u * 1.0)
        topRightRadius: Math.round(root.u * 1.0)
        visible: root.selecting && !root.nowPlayingOpen
        z: 6

        anchors {
            bottom: parent.bottom
            left: parent.left
            right: parent.right
        }

        // Touches stay in the bar (never reach the list below).
        MouseArea {
            acceptedButtons: Qt.AllButtons
            anchors.fill: parent
            preventStealing: true
        }
        Item {
            id: selectHead

            height: Math.round(root.u * 2.8)
            width: parent.width

            Item {
                id: selectClose

                height: parent.height
                width: Math.round(root.u * 3.2)

                DJ.PlayerIcon {
                    anchors.centerIn: parent
                    color: root.textMain
                    height: Math.round(root.u * 1.2)
                    name: "close"
                    width: height
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.clearSelection()
                }
            }
            Text {
                anchors.left: selectClose.right
                anchors.verticalCenter: parent.verticalCenter
                color: root.textMain
                font.pixelSize: Math.round(root.f * 0.95)
                font.weight: Font.DemiBold
                text: root.selectedCount + " selected"
            }
            Text {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                color: root.accent
                font.pixelSize: Math.round(root.f * 0.9)
                font.weight: Font.DemiBold
                leftPadding: root.u
                rightPadding: Math.round(root.u * 1.2)
                text: "All"
                visible: root.pcSource || root.historyTab

                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -Math.round(root.u * 0.6)
                    onClicked: root.selectAllRows()
                }
            }
        }
        Row {
            id: selectActions

            anchors.top: selectHead.bottom
            height: Math.round(root.u * 4.2)
            width: parent.width

            Repeater {
                model: selectBar.actions

                Rectangle {
                    id: selectAction

                    required property var modelData
                    readonly property color tint: modelData.danger ? "#ff6b6b" : root.textMain

                    color: selectTap.pressed ? "#33333d" : "transparent"
                    height: selectActions.height
                    radius: Math.round(root.u * 0.5)
                    width: selectActions.width / selectBar.actions.length

                    DJ.PlayerIcon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        color: selectAction.tint
                        height: Math.round(root.u * 1.7)
                        name: selectAction.modelData.icon
                        width: height
                        y: Math.round(root.u * 0.5)
                    }
                    Text {
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: Math.round(root.u * 0.4)
                        color: selectAction.tint
                        font.pixelSize: Math.round(root.f * 0.66)
                        fontSizeMode: Text.HorizontalFit
                        horizontalAlignment: Text.AlignHCenter
                        minimumPixelSize: Math.round(root.f * 0.45)
                        text: selectAction.modelData.t
                        width: parent.width
                    }
                    MouseArea {
                        id: selectTap

                        anchors.fill: parent
                        onClicked: selectBar.run(selectAction.modelData.id)
                    }
                }
            }
        }
    }

    // ================= mini player =================
    Rectangle {
        id: miniPlayer

        enabled: !root.popupOpen

        // Swiping: how far cover and title follow the finger; they slide out and the next
        // track slides in from the other side.
        property real slideX: 0
        property int slideDir: 0
        function finishSlide(dir) {
            miniPlayer.slideDir = dir;
            slideOut.to = dir < 0 ? -miniPlayer.width : miniPlayer.width;
            slideOut.start();
        }
        NumberAnimation {
            id: slideOut

            duration: 140
            easing.type: Easing.InQuad
            property: "slideX"
            target: miniPlayer

            onFinished: {
                if (miniPlayer.slideDir < 0)
                    root.next(false);
                else
                    root.previous();
                miniPlayer.slideX = -slideOut.to * 0.6;
                slideIn.start();
            }
        }
        NumberAnimation {
            id: slideIn

            duration: 180
            easing.type: Easing.OutCubic
            property: "slideX"
            target: miniPlayer
            to: 0
        }
        NumberAnimation {
            id: slideBack

            duration: 150
            easing.type: Easing.OutCubic
            property: "slideX"
            target: miniPlayer
            to: 0
        }

        border.color: Qt.rgba(1, 1, 1, 0.08)
        border.width: 1
        clip: true
        color: Qt.rgba(0.06, 0.06, 0.07, 0.88)
        height: Math.round(root.u * 4.6)
        radius: Math.round(root.u * 0.7)
        // PREPARATION: not shown (the deck at the top has the buttons).
        visible: root.current !== null && !root.nowPlayingOpen && !root.desktop && !root.prep && !root.selecting

        anchors {
            bottom: parent.bottom
            bottomMargin: Math.round(root.u * 0.6) + root.navInset
            left: parent.left
            leftMargin: Math.round(root.u * 0.5)
            right: parent.right
            rightMargin: Math.round(root.u * 0.5)
        }

        // The waveform of the track as the progress (taps open the song screen).
        DJ.PlayerWaveform {
            interactive: false
            height: Math.round(root.u * 0.7)
            levels: nowPlaying.sketchLevels
            player: root
            position: positionProxy.value
            restColor: "#3a3a42"

            anchors {
                bottom: parent.bottom
                bottomMargin: Math.round(root.u * 0.25)
                left: parent.left
                leftMargin: Math.round(root.u * 0.6)
                right: parent.right
                rightMargin: Math.round(root.u * 0.6)
            }
        }
        Rectangle {
            id: miniCover

            opacity: 1 - Math.min(0.7, Math.abs(miniPlayer.slideX) / miniPlayer.width)
            transform: Translate {
                x: miniPlayer.slideX
            }
            clip: true
            color: root.accent
            height: Math.round(root.u * 2.6)
            radius: Math.round(root.u * 0.35)
            width: height

            anchors {
                left: parent.left
                leftMargin: Math.round(root.u * 0.6)
                verticalCenter: parent.verticalCenter
                verticalCenterOffset: -Math.round(root.u * 0.35)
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
            opacity: 1 - Math.min(0.8, Math.abs(miniPlayer.slideX) / (miniPlayer.width * 0.6))
            transform: Translate {
                x: miniPlayer.slideX
            }

            anchors {
                left: miniCover.right
                leftMargin: Math.round(root.u * 0.7)
                right: miniButtons.left
                rightMargin: Math.round(root.u * 0.6)
                verticalCenter: parent.verticalCenter
                verticalCenterOffset: -Math.round(root.u * 0.35)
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
        // A tap opens the song screen, a swipe to the left / right plays the next / previous
        // track. (MouseAreas: a TapHandler let the tap through to the track list below.)
        MouseArea {
            id: miniArea

            property real startX: 0
            property bool swiping: false

            acceptedButtons: Qt.AllButtons
            anchors.fill: parent
            preventStealing: true

            onPressed: mouse => {
                startX = mouse.x;
                swiping = false;
            }
            onPositionChanged: mouse => {
                if (Math.abs(mouse.x - startX) > root.u * 0.8)
                    swiping = true;
                if (swiping && !slideOut.running && !slideIn.running)
                    miniPlayer.slideX = mouse.x - startX;
            }
            onReleased: mouse => {
                const dx = mouse.x - startX;
                if (swiping && dx < -root.u * 3)
                    miniPlayer.finishSlide(-1);
                else if (swiping && dx > root.u * 3)
                    miniPlayer.finishSlide(1);
                else if (swiping)
                    slideBack.start();
                else
                    root.nowPlayingOpen = true;
                swiping = false;
            }
        }
        Row {
            id: miniButtons

            spacing: Math.round(root.u * 1.0)

            anchors {
                right: parent.right
                rightMargin: Math.round(root.u * 1.1)
                verticalCenter: parent.verticalCenter
                verticalCenterOffset: -Math.round(root.u * 0.35)
            }

            // The key of the track.
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.85)
                font.weight: Font.DemiBold
                text: root.keyShownOf(root.current)
                visible: text !== ""
            }
            DJ.PlayerIcon {
                color: root.textMain
                height: Math.round(root.u * 1.8)
                name: root.playing ? "pause" : "play"
                width: height

                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -root.u * 0.5
                    onClicked: root.togglePlay()
                }
            }
        }
    }

    // ================= computer: side bar and bar at the bottom =================
    // A row of the track table: the current track orange, the one under the mouse lighter,
    // every second row a touch lighter.
    function rowColor(isCurrent, hovered, index, selected) {
        if (isCurrent)
            return Qt.rgba(1, 0.48, 0.1, hovered ? 0.2 : 0.14);
        if (selected)
            return Qt.rgba(0.4, 0.58, 1, hovered ? 0.3 : 0.24);
        if (hovered)
            return Qt.rgba(1, 1, 1, 0.07);
        return index % 2 ? Qt.rgba(1, 1, 1, 0.025) : "transparent";
    }
    // Volume before the speaker switched the sound off.
    property real volumeBeforeMute: 1
    Mixxx.ControlProxy {
        id: volumeProxy

        group: root.activeGroup
        key: "volume"
    }

    // An entry of the side bar: icon and name, the chosen one orange.
    component SideItem: Rectangle {
        id: sideItem

        property string icon: ""
        property alias text: sideText.text
        property bool active: false
        // How many songs (small, at the right).
        property string count: ""
        signal clicked

        color: active ? Qt.rgba(1, 0.48, 0.1, 0.14) : (sideHover.hovered ? Qt.rgba(1, 1, 1, 0.06) : "transparent")
        height: Math.round(root.u * (sideBar.height < root.u * 38 ? 2.0 : 2.3))
        radius: Math.round(root.u * 0.35)
        width: parent ? parent.width : 100

        Rectangle {
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            color: root.accent
            height: parent.height * 0.5
            radius: width / 2
            visible: sideItem.active
            width: Math.max(2, Math.round(root.u * 0.15))
        }
        DJ.PlayerIcon {
            id: sideIcon

            anchors.left: parent.left
            anchors.leftMargin: Math.round(root.u * 0.7)
            anchors.verticalCenter: parent.verticalCenter
            color: sideItem.active ? root.accent : "#a6a6b0"
            height: Math.round(root.u * 1.1)
            name: sideItem.icon
            width: height
        }
        Text {
            id: sideText

            anchors.left: sideIcon.right
            anchors.leftMargin: Math.round(root.u * 0.7)
            anchors.right: sideCountText.left
            anchors.rightMargin: Math.round(root.u * 0.3)
            anchors.verticalCenter: parent.verticalCenter
            color: sideItem.active ? "#ffffff" : "#c8c8d0"
            elide: Text.ElideRight
            font.pixelSize: Math.round(root.f * 0.8)
            font.weight: sideItem.active ? Font.DemiBold : Font.Normal
        }
        Text {
            id: sideCountText

            anchors.right: parent.right
            anchors.rightMargin: Math.round(root.u * 0.6)
            anchors.verticalCenter: parent.verticalCenter
            color: sideItem.active ? Qt.lighter(root.accent, 1.2) : "#6e6e78"
            font.pixelSize: Math.round(root.f * 0.65)
            text: sideItem.count
        }
        HoverHandler {
            id: sideHover

            cursorShape: Qt.PointingHandCursor
        }
        MouseArea {
            anchors.fill: parent
            onClicked: sideItem.clicked()
        }
    }
    // A playlist or folder in the tree of the sidebar.
    component SideTreeRow: Rectangle {
        id: treeRow

        required property var modelData
        readonly property bool active: root.pcPlaylist === "id:" + modelData.id
        readonly property bool isTreeRow: true
        readonly property string dropMode: root.trackDropId !== "" && root.trackDropId === modelData.id ? "into"
            : root.treeDropId === modelData.id ? root.treeDropMode : ""
        property bool dragged: false
        property point pressPos: Qt.point(0, 0)

        border.color: root.accent
        border.width: dropMode === "into" ? 1 : 0
        color: dropMode === "into" ? Qt.rgba(1, 0.48, 0.1, 0.22) : (active ? Qt.rgba(1, 0.48, 0.1, 0.14) : (treeHover.hovered && !root.treeDrag ? Qt.rgba(1, 1, 1, 0.06) : "transparent"))
        opacity: root.treeDrag && root.treeDrag.id === modelData.id ? 0.4 : 1
        height: Math.round(root.u * 1.9)
        radius: Math.round(root.u * 0.35)
        width: parent ? parent.width : 100

        Text {
            id: treeArrow

            anchors.left: parent.left
            anchors.leftMargin: Math.round(root.u * (1.4 + 0.9 * treeRow.modelData.depth))
            anchors.verticalCenter: parent.verticalCenter
            color: treeRow.modelData.isFolder ? "#e8b45a" : (treeRow.active ? root.accent : "#8a8a96")
            font.pixelSize: Math.round(root.f * (treeRow.modelData.isFolder ? 0.7 : 0.75))
            horizontalAlignment: Text.AlignHCenter
            text: treeRow.modelData.isFolder ? (treeRow.modelData.open ? "\u25BE" : "\u25B8") : "\u266A"
            width: Math.round(root.u * 0.9)
        }
        Text {
            anchors.left: treeArrow.right
            anchors.leftMargin: Math.round(root.u * 0.4)
            anchors.right: treeCount.left
            anchors.rightMargin: Math.round(root.u * 0.3)
            anchors.verticalCenter: parent.verticalCenter
            color: treeRow.active ? "#ffffff" : "#c8c8d0"
            elide: Text.ElideRight
            font.pixelSize: Math.round(root.f * 0.75)
            font.weight: treeRow.active || treeRow.modelData.isFolder ? Font.DemiBold : Font.Normal
            text: (root.isFavourite(treeRow.modelData.id) ? "\u2605 " : "") + treeRow.modelData.label
        }
        // How many songs are in it.
        Text {
            id: treeCount

            anchors.right: parent.right
            anchors.rightMargin: Math.round(root.u * 0.6)
            anchors.verticalCenter: parent.verticalCenter
            color: treeRow.active ? Qt.lighter(root.accent, 1.2) : "#6e6e78"
            font.pixelSize: Math.round(root.f * 0.62)
            text: treeRow.modelData.count > 0 ? String(treeRow.modelData.count) : ""
        }
        // Drop marks: a line above / below.
        Rectangle {
            color: root.accent
            height: 2
            visible: treeRow.dropMode === "before" || treeRow.dropMode === "after"
            width: parent.width
            y: treeRow.dropMode === "before" ? -1 : parent.height - 1
        }
        HoverHandler {
            id: treeHover

            cursorShape: root.treeDrag ? Qt.ClosedHandCursor : Qt.PointingHandCursor
        }
        MouseArea {
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            anchors.fill: parent
            cursorShape: root.treeDrag ? Qt.ClosedHandCursor : Qt.PointingHandCursor
            // Dragging moves the entry (the sidebar does not scroll meanwhile).
            preventStealing: true
            onPressed: mouse => {
                treeRow.pressPos = Qt.point(mouse.x, mouse.y);
                treeRow.dragged = false;
            }
            onPositionChanged: mouse => {
                if (!(mouse.buttons & Qt.LeftButton))
                    return;
                if (!root.treeDrag) {
                    if (!root.playlistEditable(treeRow.modelData))
                        return;
                    if (Math.abs(mouse.x - treeRow.pressPos.x) + Math.abs(mouse.y - treeRow.pressPos.y) < root.u * 0.6)
                        return;
                    root.treeDrag = treeRow.modelData;
                    treeRow.dragged = true;
                }
                root.updateTreeDrop(treeRow, mouse.x, mouse.y);
            }
            onReleased: {
                if (treeRow.dragged)
                    root.finishTreeDrag();
            }
            onCanceled: {
                treeRow.dragged = false;
                root.treeDrag = null;
                root.treeScroll = 0;
                root.clearTreeDrop();
            }
            onClicked: mouse => {
                if (treeRow.dragged) {
                    treeRow.dragged = false;
                    return;
                }
                if (mouse.button === Qt.RightButton) {
                    if (root.playlistEditable(treeRow.modelData))
                        playlistActions.openFor(treeRow.modelData, treeRow, mouse.x, mouse.y);
                    return;
                }
                if (root.searchOpen)
                    root.closeSearch();
                root.nowPlayingOpen = false;
                root.openEntry(treeRow.modelData);
            }
        }
    }
    component SideTitle: Text {
        bottomPadding: Math.round(root.u * 0.3)
        color: "#6e6e78"
        font.letterSpacing: 1
        font.pixelSize: Math.round(root.f * 0.6)
        leftPadding: Math.round(root.u * 0.7)
        topPadding: Math.round(root.u * (sideBar.height < root.u * 38 ? 0.5 : 0.9))
    }
    // A round button of the bar (icon only).
    component BarButton: Item {
        id: barButton

        property string icon: ""
        property bool on: false
        property bool main: false
        signal clicked

        height: Math.round(root.u * (main ? 2.6 : 1.9))
        width: height

        Rectangle {
            anchors.fill: parent
            color: barButton.main ? (barArea.pressed ? Qt.darker(root.accent, 1.2) : barHover.hovered ? Qt.lighter(root.accent, 1.1) : root.accent)
                                  : (barHover.hovered ? Qt.rgba(1, 1, 1, 0.08) : "transparent")
            radius: width / 2
        }
        DJ.PlayerIcon {
            anchors.centerIn: parent
            color: barButton.main ? "#111111" : (barButton.on ? root.accent : (barHover.hovered ? "#ffffff" : "#c8c8d0"))
            height: Math.round(parent.height * (barButton.main ? 0.42 : 0.56))
            name: barButton.icon
            width: height
        }
        HoverHandler {
            id: barHover

            cursorShape: Qt.PointingHandCursor
        }
        MouseArea {
            id: barArea

            anchors.fill: parent
            onClicked: barButton.clicked()
        }
    }

    Rectangle {
        id: sideBar
        // Computer: hidden while the song screen covers it (it is see-through there).
        opacity: root.libraryCovered ? 0 : 1
        // Hidden under the song screen: no clicks either.
        enabled: !root.libraryBlocked

        color: Qt.rgba(0.05, 0.05, 0.06, 0.6 * root.windowOpacity)
        visible: root.desktop
        width: root.sideWidth

        anchors {
            bottom: desktopBar.top
            left: parent.left
            top: parent.top
        }
        Rectangle {
            anchors.right: parent.right
            color: Qt.rgba(1, 1, 1, 0.06)
            height: parent.height
            width: 1
        }
        // A right click on the sidebar: which sections are shown (and new playlists).
        MouseArea {
            acceptedButtons: Qt.RightButton
            anchors.fill: parent
            onClicked: mouse => root.openMenuAt(sectionMenu, parent, mouse.x, mouse.y)
        }
        // A small window: the entries scroll (the DEVICE part stays at the bottom).
        Flickable {
            id: sideFlick

            anchors.bottom: sideDevice.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            contentHeight: sideColumn.height + Math.round(root.u * 1.5)
            interactive: contentHeight > height

        Column {
            id: sideColumn

            spacing: Math.round(root.u * 0.12)
            width: parent.width - Math.round(root.u * 1.4)
            x: Math.round(root.u * 0.7)
            y: Math.round(root.u * 1.5)

            // FLXXX3
            Row {
                bottomPadding: Math.round(root.u * 1.0)
                leftPadding: Math.round(root.u * 0.7)

                Repeater {
                    model: [{ t: "FL", c: "#ffffff" }, { t: "XXX", c: root.accent }, { t: "3", c: "#ffffff" }]

                    Text {
                        required property var modelData

                        color: modelData.c
                        font.letterSpacing: 1.5
                        font.pixelSize: Math.round(root.f * 1.5)
                        font.weight: Font.Bold
                        text: modelData.t
                    }
                }
            }
            SideTitle {
                text: "LIBRARY"
            }
            Repeater {
                model: root.shownTabs

                Column {
                    id: sideSection

                    required property var modelData

                    width: parent ? parent.width : 100

                    SideItem {
                        active: root.tab === sideSection.modelData.id && !root.searchOpen
                            && !(root.sideTree && sideSection.modelData.id === "playlists" && root.pcPlaylist !== "")
                        count: root.sideCount(sideSection.modelData.id)
                        icon: root.tabIcon(sideSection.modelData.id)
                        text: sideSection.modelData.t
                        onClicked: {
                            // Computer: "Playlists" again closes / opens the tree below it.
                            if (root.sideTree && sideSection.modelData.id === "playlists" && root.tab === "playlists" && !root.searchOpen) {
                                root.sideTreeShown = !root.sideTreeShown;
                                return;
                            }
                            if (sideSection.modelData.id === "playlists")
                                root.sideTreeShown = true;
                            if (root.searchOpen)
                                root.closeSearch();
                            root.nowPlayingOpen = false;
                            root.selectTab(sideSection.modelData.id);
                        }
                    }
                    SideItem {
                        icon: "check"
                        text: "Compare playlists …"
                        visible: root.sideTree && sideSection.modelData.id === "playlists" && root.sideTreeShown && root.canCompare && !root.searchOpen
                        onClicked: playlistCompare.openFor("")
                    }
                    // Computer, rekordbox library: the playlists as a tree right here; a click
                    // shows the songs on the right, a folder opens / closes.
                    Repeater {
                        model: root.sideTree && sideSection.modelData.id === "playlists" && ((root.sideTreeShown && root.tab === "playlists" && !root.searchOpen) || root.treeForDrag) ? root.playlistEntries : []

                        SideTreeRow {}
                    }
                }
            }
        }
        }
        // DEVICE: always in view at the bottom of the sidebar.
        Column {
            id: sideDevice

            anchors.bottom: parent.bottom
            anchors.bottomMargin: Math.round(root.u * 0.6)
            spacing: Math.round(root.u * 0.12)
            width: parent.width - Math.round(root.u * 1.4)
            x: Math.round(root.u * 0.7)

            SideTitle {
                text: "DEVICE"
            }
            SideItem {
                icon: "sync"
                text: Mixxx.PcSync.serverAvailable ? "Connect Phone" : "Connect to PC"
                onClicked: syncDialog.open()
            }
            SideItem {
                icon: "source"
                text: "Source"
                // Computer with rekordbox: one library; Source chooses its music folders.
                onClicked: root.oneLibrary ? folderDialog.openList() : sourceMenu.open()
            }
            // PREPARATION on the computer: every text of the songs right in the list.
            SideItem {
                active: root.tagShown
                icon: "edit"
                text: "Edit Tags"
                visible: root.prep && root.pcSource && Mixxx.PcSync.serverAvailable
                onClicked: root.toggleTagMode()
            }
            // PREPARATION on the computer: playlists onto a stick for the CDJs.
            SideItem {
                icon: "usb"
                text: "Export"
                visible: root.prep && Mixxx.PcSync.serverAvailable
                onClicked: cdjExport.open()
            }
            // PREPARATION on the computer: the same loudness, another format.
            SideItem {
                icon: "sliders"
                text: "Normalize / Convert"
                visible: root.prep && root.pcSource && Mixxx.PcSync.serverAvailable
                onClicked: convertDialog.open()
            }
            SideItem {
                icon: "more"
                text: "Shortcuts"
                visible: root.prep && root.desktop
                onClicked: prepKeys.open()
            }
            SideItem {
                icon: "sliders"
                text: "Utility"
                onClicked: settingsDialog.open()
            }
        }
        // The right edge: drag it to make the sidebar wider or narrower.
        MouseArea {
            id: sideGrip

            property real startX: 0
            property real startUnits: 0

            cursorShape: Qt.SplitHCursor
            height: parent.height
            hoverEnabled: true
            width: Math.round(root.u * 0.8)
            x: parent.width - Math.round(width / 2)
            z: 10

            onDoubleClicked: {
                root.sideUnits = 15;
                Mixxx.Config.setAndroidSetting("player_side_width", "15");
            }
            onPositionChanged: mouse => {
                if (!pressed)
                    return;
                const gx = mapToItem(root, mouse.x, 0).x;
                root.sideUnits = Math.max(9, Math.min(32, startUnits + (gx - startX) / root.u));
            }
            onPressed: mouse => {
                startX = mapToItem(root, mouse.x, 0).x;
                startUnits = root.sideUnits;
            }
            onReleased: Mixxx.Config.setAndroidSetting("player_side_width", root.sideUnits.toFixed(2))

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                color: sideGrip.pressed ? root.accent : Qt.rgba(1, 1, 1, 0.25)
                height: parent.height
                visible: sideGrip.containsMouse || sideGrip.pressed
                width: 2
            }
        }
    }

    Rectangle {
        id: desktopBar

        enabled: !root.popupOpen

        // Seconds of the current track (for the times at the seek bar).
        readonly property real length: durationProxy.value

        color: Qt.rgba(0.03, 0.03, 0.04, 0.2 + 0.58 * root.windowOpacity)
        height: root.barHeight
        visible: root.desktop && !root.prep
        z: 20

        anchors {
            bottom: parent.bottom
            left: parent.left
            right: parent.right
        }
        Rectangle {
            color: Qt.rgba(1, 1, 1, 0.07)
            height: 1
            width: parent.width
        }
        // While a track is dragged: the bar lights up as the target.
        Rectangle {
            anchors.fill: parent
            color: root.accent
            opacity: root.dragging ? (root.dragOverBar ? 0.28 : 0.1) : 0
            visible: root.dragging

            Text {
                anchors.centerIn: parent
                color: "#ffffff"
                font.pixelSize: Math.round(root.f * 0.9)
                text: root.current ? "Drop: add to queue" : "Drop: load the track"
                visible: root.dragOverBar
            }
        }
        // A click anywhere on the free space of the bar opens / closes the song screen.
        MouseArea {
            anchors.fill: parent
            cursorShape: root.current ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: {
                if (root.current)
                    root.nowPlayingOpen = !root.nowPlayingOpen;
            }
        }

        // ---- left: the current track (a click opens the song screen) ----
        Item {
            id: barNow

            anchors {
                bottom: parent.bottom
                left: parent.left
                leftMargin: Math.round(root.u * 1.0)
                top: parent.top
            }
            width: parent.width * 0.28

            Rectangle {
                id: barCover

                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                border.color: Qt.rgba(1, 1, 1, 0.1)
                border.width: 1
                clip: true
                color: "#16161b"
                height: Math.round(root.barHeight - root.u * 1.4)
                radius: Math.round(root.u * 0.3)
                width: height

                Row {
                    anchors.centerIn: parent
                    visible: barCoverImage.status !== Image.Ready

                    Repeater {
                        model: [{ t: "FL", c: "#ffffff" }, { t: "XXX", c: root.accent }, { t: "3", c: "#ffffff" }]

                        Text {
                            required property var modelData

                            color: modelData.c
                            font.pixelSize: Math.round(root.f * 0.5)
                            font.weight: Font.Bold
                            opacity: 0.4
                            text: modelData.t
                        }
                    }
                }
                Image {
                    id: barCoverImage

                    anchors.fill: parent
                    asynchronous: true
                    fillMode: Image.PreserveAspectCrop
                    source: root.current ? root.current.cover || "" : ""
                    sourceSize: Qt.size(128, 128)
                }
            }
            Column {
                spacing: Math.round(root.u * 0.1)

                anchors {
                    left: barCover.right
                    leftMargin: Math.round(root.u * 0.8)
                    right: parent.right
                    verticalCenter: parent.verticalCenter
                }
                Text {
                    color: "#ffffff"
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.f * 0.85)
                    font.weight: Font.DemiBold
                    text: root.current ? root.fieldOf(root.current, "title") : "Nothing playing"
                    width: parent.width
                }
                Text {
                    color: "#a6a6b0"
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.f * 0.72)
                    text: root.current ? root.fieldOf(root.current, "artist") : "Choose a track"
                    width: parent.width
                }
            }
            HoverHandler {
                cursorShape: root.current ? Qt.PointingHandCursor : Qt.ArrowCursor
            }
            MouseArea {
                anchors.fill: parent
                onClicked: {
                    if (root.current)
                        root.nowPlayingOpen = !root.nowPlayingOpen;
                }
            }
        }

        // ---- middle: the buttons and the seek bar ----
        Column {
            spacing: Math.round(root.u * 0.35)
            width: Math.min(parent.width * 0.4, root.u * 34)

            anchors {
                horizontalCenter: parent.horizontalCenter
                verticalCenter: parent.verticalCenter
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Math.round(root.u * 1.0)

                BarButton {
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "shuffle"
                    on: root.shuffle
                    onClicked: root.shuffle = !root.shuffle
                }
                BarButton {
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "prev"
                    onClicked: root.previous()
                }
                BarButton {
                    anchors.verticalCenter: parent.verticalCenter
                    icon: root.playing ? "pause" : "play"
                    main: true
                    onClicked: root.togglePlay()
                }
                BarButton {
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "next"
                    onClicked: root.next(false)
                }
                BarButton {
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "repeat"
                    on: root.repeat
                    onClicked: root.repeat = !root.repeat
                }
            }
            Item {
                height: Math.round(root.u * 1.9)
                width: parent.width

                Text {
                    id: barTime

                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#8a8a94"
                    font.pixelSize: Math.round(root.f * 0.6)
                    horizontalAlignment: Text.AlignRight
                    text: root.current ? root.timeText(positionProxy.value * desktopBar.length) : "0:00"
                    width: Math.round(root.u * 2.6)
                }
                Text {
                    id: barLength

                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#8a8a94"
                    font.pixelSize: Math.round(root.f * 0.6)
                    text: root.timeText(desktopBar.length)
                    width: Math.round(root.u * 2.6)
                }
                DJ.PlayerWaveform {
                    id: seekBar

                    active: root.current !== null
                    anchors.left: barTime.right
                    anchors.leftMargin: Math.round(root.u * 0.6)
                    anchors.right: barLength.left
                    anchors.rightMargin: Math.round(root.u * 0.6)
                    anchors.verticalCenter: parent.verticalCenter
                    height: parent.height
                    levels: root.current ? nowPlaying.sketchLevels : []
                    player: root
                    position: positionProxy.value

                    onSeek: position => positionProxy.value = position
                }
            }
        }

        // ---- right: key, BPM and the volume ----
        // The wheel near the volume changes it (not only right on the slider).
        Item {
            height: parent.height
            width: Math.round(root.u * 13)

            anchors.right: parent.right

            WheelHandler {
                onWheel: event => volumeProxy.value = Math.max(0, Math.min(1, volumeProxy.value + (event.angleDelta.y / 120) * 0.05))
            }
        }
        Row {
            spacing: Math.round(root.u * 0.9)

            anchors {
                right: parent.right
                rightMargin: Math.round(root.u * 1.4)
                verticalCenter: parent.verticalCenter
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: "#ffffff"
                font.pixelSize: Math.round(root.f * 0.95)
                font.weight: Font.Bold
                text: root.keyShownOf(root.current)
                visible: text !== ""
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: "#a6a6b0"
                font.pixelSize: Math.round(root.f * 0.75)
                text: bpmProxy.value > 0 ? Math.round(bpmProxy.value) + " BPM" : ""
                visible: text !== ""
            }
            DJ.PlayerIcon {
                anchors.verticalCenter: parent.verticalCenter
                color: "#c8c8d0"
                height: Math.round(root.u * 1.2)
                level: volumeProxy.value <= 0.001 ? 0 : (volumeProxy.value < 0.34 ? 1 : (volumeProxy.value < 0.67 ? 2 : 3))
                name: "volume"
                width: height

                // Sound off / on (the volume before comes back). It lay on the bar, whose
                // click opened the song screen.
                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -Math.round(root.u * 0.4)
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        if (volumeProxy.value > 0.001) {
                            root.volumeBeforeMute = volumeProxy.value;
                            volumeProxy.value = 0;
                        } else {
                            volumeProxy.value = root.volumeBeforeMute > 0.001 ? root.volumeBeforeMute : 1;
                        }
                    }
                }
            }
            Item {
                anchors.verticalCenter: parent.verticalCenter
                height: Math.round(root.u * 1.0)
                width: Math.round(root.u * 6)

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    color: Qt.rgba(1, 1, 1, 0.14)
                    height: 3
                    radius: 1.5
                    width: parent.width

                    Rectangle {
                        color: "#e6e6ea"
                        height: parent.height
                        radius: height / 2
                        width: parent.width * Math.max(0, Math.min(1, volumeProxy.value))
                    }
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#ffffff"
                    height: Math.round(root.u * 0.7)
                    radius: height / 2
                    visible: volumeHover.hovered
                    width: height
                    x: parent.width * Math.max(0, Math.min(1, volumeProxy.value)) - width / 2
                }
                HoverHandler {
                    id: volumeHover

                    cursorShape: Qt.PointingHandCursor
                }
                MouseArea {
                    anchors.fill: parent

                    onPositionChanged: mouse => {
                        if (pressed)
                            volumeProxy.value = Math.max(0, Math.min(1, mouse.x / width));
                    }
                    onPressed: mouse => volumeProxy.value = Math.max(0, Math.min(1, mouse.x / width))
                    onWheel: wheel => volumeProxy.value = Math.max(0, Math.min(1, volumeProxy.value + (wheel.angleDelta.y / 120) * 0.05))
                }
            }
        }
    }

    // ================= NOW PLAYING =================
    DJ.PlayerNowPlaying {
        id: nowPlaying

        enabled: !root.popupOpen

        // Computer: above the bar at the bottom (it stays).
        height: parent.height - root.barHeight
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

    // Explanations of buttons under the mouse (computer).
    readonly property alias hint: hintBox
    DJ.HintBox {
        id: hintBox
    }

    // ================= menus =================
    // What the rows of the settings page do (library, sync, app).
    function menuAction(a) {
        if (a === "dj") {
            settingsDialog.close();
            AdvSettings.playerMode = false;
        } else if (a === "player" || a === "prep") {
            settingsDialog.close();
            AdvSettings.prepMode = a === "prep";
        } else if (a === "sync") {
            syncDialog.open();
        } else if (a === "folders") {
            folderDialog.openList();

        } else if (a === "rescan") {
            // New and moved files of the music folders; the list refreshes when the
            // scan ends (Connections below).
            if (!Mixxx.Library.libraryScanActive)
                Mixxx.Library.rescanLibrary();
        } else if (a === "rbimport") {
            Mixxx.PcSync.importFromRekordbox();
        } else if (a === "rbexport") {
            // Unusually many changes (or a big deletion): the list first, written after its OK.
            if (Mixxx.PcSync.changesState === "confirm") {
                settingsDialog.close();
                reviewDialog.open();
            } else if (Mixxx.PcSync.pendingChanges > 0) {
                Mixxx.PcSync.writeChangesNow();
            }
        } else if (a === "foldersort") {
            settingsDialog.close();
            folderSort.open();
        } else if (a === "sendlog") {
            Mixxx.DeviceStatus.sendLog();
        } else if (a === "quit") {
            quitDialog.open();
        } else if (a === "source") {
            settingsDialog.close();
            if (root.oneLibrary)
                folderDialog.openList();
            else
                sourceMenu.open();
        }
    }
    // Computer: files into folders by the rules of the user.
    DJ.PlayerFolderSort {
        id: folderSort

        player: root
    }
    // Which songs are in more than one playlist.
    DJ.PlaylistCompare {
        id: playlistCompare

        player: root
    }
    readonly property bool canCompare: root.pcSource && root.tab === "playlists" && Mixxx.PcSync.playlistCount > 1
    // Files were moved: the queue finds them at their new place.
    Connections {
        function onFilesMoved(urls) {
            // (A url can be written with or without %20.)
            const plain = url => { try { return decodeURIComponent(url); } catch (e) { return String(url); } };
            const now = {};
            Object.keys(urls).forEach(url => now[plain(url)] = urls[url]);
            if (now[plain(root.selectedUrl)] !== undefined)
                root.selectedUrl = now[plain(root.selectedUrl)];
            tagEditor.fileMoved(url => now[plain(url)]);
            if (root.queue.some(e => now[plain(e.url)] !== undefined))
                root.queue = root.queue.map(e => {
                    const url = now[plain(e.url)];
                    return url === undefined ? e : Object.assign({}, e, { url: url, info: Object.assign({}, e.info, { url: url }) });
                });
            root.listRevision++;
        }

        target: Mixxx.PcSync
    }
    // The computer without the library of rekordbox: which source is shown.
    DJ.KitWindow {
        id: sourceMenu

        readonly property var sources: {
            const list = [];
            if (Mixxx.DeviceStatus.stick1Present)
                list.push({ kind: "USB1", t: Mixxx.DeviceStatus.stickInfo(1).label || "USB1" });
            if (Mixxx.DeviceStatus.stick2Present)
                list.push({ kind: "USB2", t: Mixxx.DeviceStatus.stickInfo(2).label || "USB2" });
            // Computer: the own music folders (UTILITY > Music folders).
            list.push({ kind: "TABLET", t: root.desktop ? "Music folders" : root.deviceName() });
            // The collection of the computer (after a WLAN SYNC).
            if (Mixxx.PcSync.trackCount > 0)
                list.push({ kind: "PC", t: root.pcSourceName() });
            return list;
        }

        designHeight: 48 + top + sources.length * 58 + 58
        designWidth: 440
        title: "Source"

        Column {
            spacing: 8
            width: parent.width
            y: sourceMenu.top

            Repeater {
                model: sourceMenu.sources

                Rectangle {
                    id: sourceRow

                    required property var modelData
                    readonly property bool chosen: modelData.kind === "PC" ? root.pcSource : (!root.pcSource && root.host && root.host.chosenSource === modelData.kind)

                    color: chosen ? Kit.tint(Kit.accent, 0.16) : sourceTap.containsMouse ? "#1affffff" : Kit.soft
                    height: 50
                    radius: 12
                    width: parent.width

                    DJ.PlayerIcon {
                        anchors.verticalCenter: parent.verticalCenter
                        color: sourceRow.chosen ? Kit.accent : Kit.dim
                        height: 19
                        name: sourceRow.modelData.kind === "PC" ? "pc" : sourceRow.modelData.kind === "TABLET" ? "folder" : "usb"
                        width: 19
                        x: 14
                    }
                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 46
                        anchors.right: sourceCheck.left
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        color: Kit.text
                        elide: Text.ElideRight
                        font.pixelSize: 15
                        font.weight: sourceRow.chosen ? Font.DemiBold : Font.Normal
                        text: sourceRow.modelData.t
                    }
                    DJ.KitCheck {
                        id: sourceCheck

                        anchors.right: parent.right
                        anchors.rightMargin: 14
                        anchors.verticalCenter: parent.verticalCenter
                        on: sourceRow.chosen
                    }
                    MouseArea {
                        id: sourceTap

                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        hoverEnabled: true
                        onClicked: {
                            const picked = sourceRow.modelData;
                            sourceMenu.close();
                            if (picked.kind === "PC") {
                                root.setPcSource(true);
                            } else {
                                root.setPcSource(false);
                                root.host.chooseSource(picked.kind, picked.t);
                            }
                            Qt.callLater(() => root.selectTab(root.tab));
                        }
                    }
                }
            }
            // New and moved files of the music folders.
            DJ.KitPill {
                enabled: !Mixxx.Library.libraryScanActive
                height: 40
                icon: "sync"
                text: Mixxx.Library.libraryScanActive ? "Scanning …" : "Scan the music folders"
                onClicked: {
                    sourceMenu.close();
                    root.menuAction("rescan");
                }
            }
        }
    }

    // ---- WLAN SYNC with FLXXX3 on the computer ----
    DJ.PlayerSyncDialog {
        id: syncDialog

        player: root
    }
    DJ.CdjExportDialog {
        id: cdjExport
    }
    DJ.SourceDialog {
        id: sourceDialog

        logic: folderDialog
        player: root
        scanCount: scanCard.count
        scanFile: scanCard.file
    }
    DJ.ConvertDialog {
        id: convertDialog

        player: root
    }
    // PREPARATION: the keys of the keyboard and their overview (F1).
    DJ.PrepKeys {
        id: prepKeys

        deck: prepDeck
        player: root
    }
    DJ.PlayerSettings {
        id: settingsDialog

        player: root
    }

    // ---- playlists of the rekordbox library: menu, name, delete, "add to playlist" ----
    component DialogButton: Rectangle {
        id: dialogButton

        property string text: ""
        property bool main: false
        // Phone, three buttons: below each other, as wide as the dialog.
        property bool full: false
        signal clicked

        color: main ? (buttonTap.pressed ? Qt.darker(root.accent, 1.2) : root.accent) : (buttonTap.pressed ? "#33333d" : (full ? Qt.rgba(1, 1, 1, 0.06) : "transparent"))
        height: Math.round(root.u * 2.4)
        radius: height / 2
        width: full && parent ? parent.width : buttonText.implicitWidth + Math.round(root.u * 2)

        Text {
            id: buttonText

            anchors.centerIn: parent
            color: dialogButton.main ? "#111111" : "#e0e0e6"
            font.pixelSize: Math.round(root.f * 0.9)
            font.weight: dialogButton.main ? Font.DemiBold : Font.Normal
            text: dialogButton.text
        }
        // A MouseArea (not a TapHandler): the click must not reach the list below when the
        // popup closes.
        MouseArea {
            id: buttonTap

            anchors.fill: parent
            onClicked: dialogButton.clicked()
        }
    }
    // A small round button of the library check.
    component ToolChip: Rectangle {
        id: chip

        property string text: ""
        property bool danger: false
        signal clicked

        color: chipTap.containsMouse ? (danger ? "#5a1d24" : Qt.rgba(1, 1, 1, 0.12)) : root.card
        height: Math.round(root.u * 2.1)
        radius: height / 2
        width: chipText.implicitWidth + Math.round(root.u * 1.6)

        Text {
            id: chipText

            anchors.centerIn: parent
            color: chipTap.containsMouse && chip.danger ? "#ffb3bb" : root.textMain
            font.pixelSize: Math.round(root.f * 0.78)
            text: chip.text
        }
        MouseArea {
            id: chipTap

            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            hoverEnabled: true
            onClicked: chip.clicked()
        }
    }
    // The width of a menu: at least `base`, wider when a row needs it (e.g. "Add 12 tracks to
    // playlist …"), at most the window.
    function menuWidth(column, base, pad) {
        let w = base;
        if (column)
            for (let i = 0; i < column.children.length; ++i) {
                const c = column.children[i];
                if (c.needWidth !== undefined)
                    w = Math.max(w, Math.ceil(c.needWidth) + 2 * pad);
            }
        return Math.min(w, root.width - 8);
    }
    component MenuRow: Rectangle {
        id: menuRow

        property string text: ""
        property bool danger: false
        property color textColor: danger ? "#ff6b6b" : root.textMain
        signal clicked

        color: menuTap.pressed || menuTap.containsMouse ? "#33333d" : "transparent"
        height: Math.round(root.u * (root.desktop ? 1.9 : 2.6))
        radius: Math.round(root.u * 0.4)
        width: parent ? parent.width : 0
        // The width the text needs (the menus grow with their longest row).
        readonly property real needWidth: visible ? menuLabel.implicitWidth + 2 * root.u : 0

        Text {
            id: menuLabel

            anchors.left: parent.left
            anchors.leftMargin: root.u
            anchors.verticalCenter: parent.verticalCenter
            color: menuRow.textColor
            font.pixelSize: Math.round(root.f * (root.desktop ? 0.8 : 0.95))
            text: menuRow.text
        }
        MouseArea {
            id: menuTap

            anchors.fill: parent
            hoverEnabled: true
            onClicked: menuRow.clicked()
        }
    }

    // Phone: how the tracks are sorted. The chosen one again: the other direction.
    readonly property var sortChoices: [{ id: "added", t: "Date added" }, { id: "created", t: "Date created" },
        { id: "title", t: "Title" }, { id: "artist", t: "Artist" }, { id: "bpm", t: "BPM" },
        { id: "key", t: "Key" }, { id: "rating", t: "Rating" }]
    function sortLabel() {
        const c = root.sortChoices.find(x => x.id === root.sortColumn);
        return c ? c.t : "#  Number";
    }
    Popup {
        id: sortMenu

        focus: true
        modal: true
        padding: Math.round(root.u * 0.4)
        parent: Overlay.overlay
        width: parent ? parent.width : 0
        y: parent ? parent.height - height : 0

        background: Rectangle {
            color: "#26262e"
            topLeftRadius: Math.round(root.u * 1.0)
            topRightRadius: Math.round(root.u * 1.0)

            // Taps on free space of the popup stay in it (never reach the list below).
            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }
        Overlay.modal: Rectangle {
            color: "#80000000"
        }

        contentItem: Column {
            bottomPadding: root.popupNavInset

            Text {
                bottomPadding: Math.round(root.u * 0.4)
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.8)
                leftPadding: root.u
                text: "Sort by"
                topPadding: Math.round(root.u * 0.6)
            }
            Repeater {
                model: [{ id: "", t: root.inPlaylist ? "#  Number (playlist order)" : "#  Number" }].concat(root.sortChoices)

                MenuRow {
                    id: sortRow

                    required property var modelData
                    readonly property bool chosen: root.sortColumn === modelData.id

                    text: modelData.t
                    textColor: chosen ? root.accent : root.textMain
                    onClicked: {
                        const id = modelData.id;
                        sortMenu.close();
                        if (id !== "" && root.sortColumn === id)
                            root.setSort(id + (root.sortDescending ? ":asc" : ":desc"));
                        else if (root.sortColumn !== id)
                            root.clickColumn(id === "" ? "num" : id);
                    }

                    // Down: newest / highest / Z first.
                    DJ.PlayerIcon {
                        anchors.right: parent.right
                        anchors.rightMargin: root.u
                        anchors.verticalCenter: parent.verticalCenter
                        color: root.accent
                        height: Math.round(root.u * 1.1)
                        name: sortRow.modelData.id === "" ? "check" : "down"
                        rotation: sortRow.modelData.id === "" || root.sortDescending ? 0 : 180
                        visible: sortRow.chosen
                        width: height
                    }
                }
            }
        }
    }

    // Menu of a track (right click / holding it): play next, queue, playlists.
    Popup {
        id: trackMenu
        // ESC closes it.
        focus: true

        property var info: ({})
        property string url: ""
        // PREPARATION: the tracks the menu is for (the chosen ones when opened on one of them).
        readonly property var targets: {
            if (!root.desktop || !root.prep || !trackMenu.opened)
                return [];
            if (!root.selection[trackMenu.url])
                return [trackMenu.info];
            return root.simpleList.filter(t => t.url !== "" && !!root.selection[t.url]);
        }
        readonly property var analysedUrls: targets.filter(t => !t.unanalysed && t.match !== undefined).map(t => trackMenu.targets.length === 1 ? trackMenu.url : t.url)
        // With a beat grid of FLXXX3 in place of the one of rekordbox.
        readonly property var ownGridUrls: targets.filter(t => !!t.ownGrid && !t.unanalysed).map(t => trackMenu.targets.length === 1 ? trackMenu.url : t.url)
        // The tracks for the playlists (the chosen ones when opened on one of them).
        readonly property var playlistTargets: trackMenu.opened ? root.chosenTracks(info, url) : []
        readonly property var rekordboxIds: root.playlistIdsOf(playlistTargets)

        // Computer: where it was clicked (-1: in the middle).
        property real atX: -1
        property real atY: -1

        function openFor(i, u, item, mx, my) {
            info = i || ({});
            url = String(u || "");
            if (url === "")
                return;
            root.openMenuAt(trackMenu, item, mx || 0, my || 0);
        }

        modal: true
        parent: Overlay.overlay
        padding: Math.round(root.u * (root.desktop ? 0.25 : 0.4))
        width: root.menuWidth(trackMenuColumn, Math.round(root.u * (root.desktop ? 12 : 16)), padding)
        x: parent ? (atX >= 0 ? Math.round(Math.min(atX, parent.width - width - 4)) : Math.round((parent.width - width) / 2)) : 0
        y: parent ? (atY >= 0 ? Math.round(Math.max(4, Math.min(atY, parent.height - height - 4))) : Math.round(parent.height * 0.25)) : 0

        background: Rectangle {
            color: "#26262e"
            radius: Math.round(root.u * 0.6)

            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }
        Overlay.modal: Rectangle {
            color: root.desktop ? "transparent" : "#80000000"
        }

        contentItem: Column {
            id: trackMenuColumn

            Text {
                color: root.textMain
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.9)
                font.weight: Font.DemiBold
                leftPadding: root.u
                rightPadding: root.u
                text: trackMenu.info.title || ""
                topPadding: Math.round(root.u * 0.4)
                width: parent.width
            }
            Text {
                bottomPadding: Math.round(root.u * 0.4)
                color: root.textDim
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.78)
                leftPadding: root.u
                rightPadding: root.u
                text: trackMenu.info.artist || ""
                visible: text !== ""
                width: parent.width
            }
            MenuRow {
                text: "Play next"
                onClicked: {
                    trackMenu.close();
                    root.queueTrack(trackMenu.info, trackMenu.url, true);
                }
            }
            MenuRow {
                text: "Add to queue"
                onClicked: {
                    trackMenu.close();
                    root.queueTrack(trackMenu.info, trackMenu.url, false);
                }
            }
            // PREPARATION: the chosen tracks when the menu was opened on one of them.
            MenuRow {
                readonly property var urls: {
                    if (!root.desktop || !root.prep)
                        return [];
                    const wanted = root.selection[trackMenu.url] ? Object.keys(root.selection) : [trackMenu.url];
                    return wanted.filter(u => root.unanalysedUrls.indexOf(u) >= 0);
                }

                text: urls.length > 1 ? "Analyse " + urls.length + " tracks" : "Analyse"
                visible: urls.length > 0
                onClicked: {
                    const list = urls;
                    trackMenu.close();
                    Mixxx.Analysis.analyze(list);
                }
            }
            MenuRow {
                text: trackMenu.analysedUrls.length > 1 ? "Analyse " + trackMenu.analysedUrls.length + " tracks again …" : "Analyse again …"
                visible: trackMenu.analysedUrls.length > 0 && !Mixxx.Analysis.running
                onClicked: {
                    const list = trackMenu.analysedUrls;
                    trackMenu.close();
                    againDialog.ask(list, false);
                }
            }
            MenuRow {
                text: trackMenu.ownGridUrls.length > 1 ? "Back to rekordbox (" + trackMenu.ownGridUrls.length + ") …" : "Back to rekordbox …"
                visible: trackMenu.ownGridUrls.length > 0 && !Mixxx.Analysis.running
                onClicked: {
                    const list = trackMenu.ownGridUrls;
                    trackMenu.close();
                    againDialog.ask(list, true);
                }
            }
            MenuRow {
                text: "Show in folder"
                visible: root.desktop
                onClicked: {
                    const u = trackMenu.url;
                    trackMenu.close();
                    Mixxx.PcSync.revealFile(u);
                }
            }
            MenuRow {
                text: "Edit info …"
                onClicked: {
                    const i = trackMenu.info;
                    const u = trackMenu.url;
                    trackMenu.close();
                    infoDialog.openFor(i, u);
                }
            }
            // The chosen tracks when the menu was opened on one of them.
            MenuRow {
                readonly property int count: trackMenu.playlistTargets.length

                text: count > 1 ? "Read tags of " + count + " tracks again" : "Read tags again"
                visible: root.desktop
                onClicked: {
                    const tracks = trackMenu.playlistTargets;
                    trackMenu.close();
                    root.readTags(tracks);
                }
            }
            MenuRow {
                text: trackMenu.rekordboxIds.length > 1 ? "Add " + trackMenu.rekordboxIds.length + " tracks to playlist …" : "Add to playlist …"
                visible: Mixxx.PcSync.playlistsEditable && trackMenu.rekordboxIds.length > 0
                onClicked: {
                    const ids = trackMenu.rekordboxIds;
                    const title = ids.length > 1 ? ids.length + " tracks" : trackMenu.info.title || "";
                    trackMenu.close();
                    playlistPicker.openFor(ids, title);
                }
            }
            // Out of the open playlist (computer: also the Del key).
            MenuRow {
                danger: true
                text: trackMenu.rekordboxIds.length > 1 ? "Remove " + trackMenu.rekordboxIds.length + " tracks from playlist" : "Remove from playlist"
                visible: root.editablePlaylist !== "" && trackMenu.rekordboxIds.length > 0 && root.pcTracks.some(t => t.url === trackMenu.url)
                onClicked: {
                    const tracks = trackMenu.playlistTargets;
                    trackMenu.close();
                    root.removeFromOpenPlaylist(tracks);
                }
            }
        }
    }

    // Menu of a playlist or folder (null: the top level of the library).
    Popup {
        id: playlistActions
        // ESC closes it.
        focus: true

        property var entry: null
        readonly property bool isFolder: !entry || !!entry.isFolder
        // Computer: where it was clicked (-1: in the middle).
        property real atX: -1
        property real atY: -1

        function openFor(e, item, mx, my) {
            entry = e;
            root.openMenuAt(playlistActions, item, mx || 0, my || 0);
        }

        modal: true
        parent: Overlay.overlay
        padding: Math.round(root.u * (root.desktop ? 0.25 : 0.4))
        width: root.menuWidth(playlistActionsColumn, Math.round(root.u * (root.desktop ? 11 : 16)), padding)
        x: parent ? (atX >= 0 ? Math.round(Math.min(atX, parent.width - width - 4)) : Math.round((parent.width - width) / 2)) : 0
        y: parent ? (atY >= 0 ? Math.round(Math.max(4, Math.min(atY, parent.height - height - 4))) : Math.round(parent.height * 0.25)) : 0

        background: Rectangle {
            color: "#26262e"
            radius: Math.round(root.u * 0.6)

            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }
        Overlay.modal: Rectangle {
            color: root.desktop ? "transparent" : "#80000000"
        }

        contentItem: Column {
            id: playlistActionsColumn

            Text {
                bottomPadding: Math.round(root.u * 0.4)
                color: root.textDim
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.8)
                leftPadding: root.u
                rightPadding: root.u
                text: playlistActions.entry ? playlistActions.entry.label : "rekordbox library"
                topPadding: Math.round(root.u * 0.4)
                visible: !root.desktop
                width: parent.width
            }
            // Phone: the star in the song screen (computer: star in "Add to playlist").
            MenuRow {
                text: root.isFavourite(playlistActions.entry ? playlistActions.entry.id : "") ? "Remove from favourites" : "Add to favourites"
                visible: !playlistActions.isFolder && !root.desktop
                onClicked: {
                    playlistActions.close();
                    root.toggleFavourite(playlistActions.entry.id);
                }
            }
            MenuRow {
                text: "Compare with …"
                visible: !playlistActions.isFolder
                onClicked: {
                    playlistActions.close();
                    playlistCompare.openFor(playlistActions.entry.id);
                }
            }
            // New: inside a folder, else right below this playlist (no entry: top level).
            MenuRow {
                text: "New playlist"
                onClicked: {
                    playlistActions.close();
                    root.newPlaylistAt(playlistActions.entry, false);
                }
            }
            MenuRow {
                text: "New folder"
                onClicked: {
                    playlistActions.close();
                    root.newPlaylistAt(playlistActions.entry, true);
                }
            }
            MenuRow {
                text: "Rename"
                visible: !!playlistActions.entry
                onClicked: {
                    playlistActions.close();
                    nameDialog.ask("rename", "", playlistActions.entry.id, playlistActions.entry.label);
                }
            }
            MenuRow {
                danger: true
                text: "Delete"
                visible: !!playlistActions.entry
                onClicked: {
                    playlistActions.close();
                    deleteDialog.ask(playlistActions.entry);
                }
            }
        }
    }

    // Right click on the sidebar (computer) / hold the tabs (phone): which sections of the
    // library are shown; new playlists and folders at the top level.
    Popup {
        id: sectionMenu
        // ESC closes it.
        focus: true

        // Computer: where it was clicked (-1: in the middle).
        property real atX: -1
        property real atY: -1

        modal: true
        padding: Math.round(root.u * (root.desktop ? 0.25 : 0.4))
        parent: Overlay.overlay
        width: Math.round(root.u * (root.desktop ? 11 : 16))
        x: parent ? (atX >= 0 ? Math.round(Math.min(atX, parent.width - width - 4)) : Math.round((parent.width - width) / 2)) : 0
        y: parent ? (atY >= 0 ? Math.round(Math.max(4, Math.min(atY, parent.height - height - 4))) : Math.round(parent.height * 0.2)) : 0

        background: Rectangle {
            color: "#26262e"
            radius: Math.round(root.u * 0.6)

            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }
        Overlay.modal: Rectangle {
            color: root.desktop ? "transparent" : "#80000000"
        }

        contentItem: Column {
            Text {
                bottomPadding: Math.round(root.u * 0.4)
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.8)
                leftPadding: root.u
                text: "Show in the library"
                topPadding: Math.round(root.u * 0.4)
            }
            Repeater {
                model: root.tabs

                MenuRow {
                    required property var modelData

                    text: (root.hiddenTabs.indexOf(modelData.id) < 0 ? "\u2713   " : "      ") + modelData.t
                    onClicked: root.toggleTabShown(modelData.id)
                }
            }
            Rectangle {
                color: Qt.rgba(1, 1, 1, 0.08)
                height: 1
                visible: newTopPlaylist.visible
                width: parent.width
            }
            MenuRow {
                id: newTopPlaylist

                text: "New playlist"
                visible: root.pcSource && Mixxx.PcSync.playlistsEditable
                onClicked: {
                    sectionMenu.close();
                    root.newPlaylistAt(null, false);
                }
            }
            MenuRow {
                text: "New folder"
                visible: newTopPlaylist.visible
                onClicked: {
                    sectionMenu.close();
                    root.newPlaylistAt(null, true);
                }
            }
        }
    }

    // The name of a new playlist / folder, or a new name.
    Popup {
        id: nameDialog
        // ESC closes it.
        focus: true

        // "playlist", "folder" or "rename"
        property string mode: "playlist"
        property string parentId: ""
        property string targetId: ""
        // A new playlist from "add to playlist": the tracks go in at once.
        property var trackIds: []
        // New one: placed before this entry of the folder ("" = at the end).
        property string beforeId: ""

        function ask(m, parentId, targetId, name, trackIds, beforeId) {
            mode = m;
            nameDialog.parentId = parentId || "";
            nameDialog.targetId = targetId || "";
            nameDialog.trackIds = trackIds || [];
            nameDialog.beforeId = beforeId || "";
            nameField.text = name || "";
            open();
            nameField.forceActiveFocus();
            nameField.selectAll();
        }
        // Android keeps the word being typed apart (pre-edit) until it is committed.
        readonly property string currentName: (nameField.text + nameField.preeditText).trim()
        function accept() {
            Qt.inputMethod.commit();
            const name = (nameField.text + nameField.preeditText).trim();
            if (name === "")
                return;
            if (mode === "rename") {
                Mixxx.PcSync.renamePlaylist(targetId, name);
            } else {
                const id = Mixxx.PcSync.createPlaylist(parentId, name, mode === "folder");
                if (id !== "" && beforeId !== "")
                    Mixxx.PcSync.movePlaylist(id, parentId, beforeId);
                if (id !== "" && trackIds.length > 0 && mode === "playlist")
                    Mixxx.PcSync.addTracksToPlaylist(id, trackIds);
                playlistPicker.listsRevision++;
                // The folder it went into opens.
                if (parentId !== "") {
                    const open = Object.assign({}, root.openFolders);
                    open["pc:" + parentId] = true;
                    root.openFolders = open;
                }
            }
            close();
        }

        modal: true
        padding: Math.round(root.u * 1.2)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 22)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round(parent.height * 0.2) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }
        Overlay.modal: Rectangle {
            color: "#b0000000"
        }

        contentItem: Column {
            spacing: Math.round(root.u * 0.8)

            Text {
                color: root.textMain
                font.pixelSize: Math.round(root.f * 1.1)
                font.weight: Font.DemiBold
                text: nameDialog.mode === "rename" ? "Rename" : nameDialog.mode === "folder" ? "New folder" : "New playlist"
            }
            TextField {
                id: nameField

                color: "#ffffff"
                font.pixelSize: Math.round(root.f * 0.95)
                inputMethodHints: Qt.ImhNoPredictiveText
                placeholderText: "Name"
                placeholderTextColor: "#7a7a86"
                width: parent.width

                background: Rectangle {
                    border.color: nameField.activeFocus ? root.accent : Qt.rgba(1, 1, 1, 0.15)
                    border.width: 1
                    color: Qt.rgba(1, 1, 1, 0.06)
                    radius: Math.round(root.u * 0.4)
                }

                onAccepted: nameDialog.accept()
            }
            Row {
                anchors.right: parent.right
                spacing: Math.round(root.u * 0.5)

                DialogButton {
                    text: "Cancel"
                    onClicked: nameDialog.close()
                }
                DialogButton {
                    main: true
                    opacity: nameDialog.currentName !== "" ? 1 : 0.4
                    text: nameDialog.mode === "rename" ? "Rename" : "Create"
                    onClicked: nameDialog.accept()
                }
            }
        }
    }

    // Phone, library check: a track with its whole path (and what can be done with it).
    Popup {
        id: checkDetails
        // ESC closes it.
        focus: true

        property var entry: ({})
        readonly property bool canTick: root.desktop || root.checkKind !== "missing"

        function openFor(e) {
            entry = e;
            open();
        }

        modal: true
        padding: Math.round(root.u * 1.2)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 30)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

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
                font.pixelSize: Math.round(root.f * 1.05)
                font.weight: Font.DemiBold
                text: checkDetails.entry.title || (checkDetails.entry.type === "file" ? "File" : "")
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
            }
            Text {
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.85)
                text: checkDetails.entry.artist || ""
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
            }
            Text {
                color: "#8a8a94"
                font.letterSpacing: 0.6
                font.pixelSize: Math.round(root.f * 0.68)
                text: root.checkKind === "missing" ? "PATH ON THE PC" : "PATH"
            }
            Text {
                color: root.textMain
                font.pixelSize: Math.round(root.f * 0.8)
                text: checkDetails.entry.path || ""
                width: parent.width
                wrapMode: Text.WrapAnywhere
            }
            Text {
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.78)
                text: (checkDetails.entry.size > 0 ? (checkDetails.entry.size / 1048576).toFixed(1) + " MB" : "")
                    + (checkDetails.entry.type === "file" ? (checkDetails.entry.size > 0 ? "  ·  " : "") + (checkDetails.entry.rekordbox ? "the PC knows it" : "only in the folder") : "")
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
            }
            Grid {
                anchors.right: parent.right
                columns: 1
                spacing: Math.round(root.u * 0.5)
                width: parent.width

                DialogButton {
                    full: true
                    main: true
                    text: "Play"
                    visible: root.checkKind !== "missing"
                    onClicked: {
                        const e = checkDetails.entry;
                        checkDetails.close();
                        root.playCheck(e);
                    }
                }
                DialogButton {
                    full: true
                    text: root.checkKind === "removed" ? "Put back" : "Remove …"
                    visible: checkDetails.canTick
                    onClicked: {
                        const e = checkDetails.entry;
                        checkDetails.close();
                        if (root.checkKind === "removed")
                            root.checkPutBack([e]);
                        else
                            root.checkDelete([e]);
                    }
                }
                DialogButton {
                    full: true
                    text: "Close"
                    onClicked: checkDetails.close()
                }
            }
        }
    }

    // Right click on a track of the library check: play, show in folder, delete.
    Popup {
        id: checkMenu
        // ESC closes it.
        focus: true

        property var entry: ({})
        // Delete works on all ticked rows when this one is ticked too.
        readonly property var targets: {
            const k = root.checkKey(entry);
            if (root.checkSel[k] && root.checkSelCount > 1)
                return root.checkSelected();
            return [entry];
        }
        property real atX: -1
        property real atY: -1

        function openFor(e, item, mx, my) {
            entry = e;
            root.openMenuAt(checkMenu, item, mx || 0, my || 0);
        }

        modal: true
        parent: Overlay.overlay
        padding: Math.round(root.u * 0.25)
        width: Math.round(root.u * 12)
        x: parent ? (atX >= 0 ? Math.round(Math.min(atX, parent.width - width - 4)) : Math.round((parent.width - width) / 2)) : 0
        y: parent ? (atY >= 0 ? Math.round(Math.max(4, Math.min(atY, parent.height - height - 4))) : Math.round(parent.height * 0.25)) : 0

        background: Rectangle {
            color: "#26262e"
            radius: Math.round(root.u * 0.6)

            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }
        Overlay.modal: Rectangle {
            color: "transparent"
        }

        contentItem: Column {
            MenuRow {
                text: "Play"
                visible: root.checkKind !== "missing"
                onClicked: {
                    const e = checkMenu.entry;
                    checkMenu.close();
                    root.playCheck(e);
                }
            }
            MenuRow {
                text: "Show in folder"
                visible: root.desktop
                onClicked: {
                    const p = checkMenu.entry.path;
                    checkMenu.close();
                    Mixxx.PcSync.revealFile(p);
                }
            }
            MenuRow {
                text: root.checkKind === "removed" ? (checkMenu.targets.length > 1 ? "Put back " + checkMenu.targets.length + " ticked" : "Put back")
                    : (checkMenu.targets.length > 1 ? (root.checkKind === "missing" ? "Delete " : "Remove ") + checkMenu.targets.length + " ticked …"
                                                    : (root.checkKind === "missing" ? "Delete …" : "Remove …"))
                onClicked: {
                    const list = checkMenu.targets;
                    checkMenu.close();
                    if (root.checkKind === "removed")
                        root.checkPutBack(list);
                    else
                        root.checkDelete(list);
                }
            }
        }
    }

    // Missing files: delete the tracks from the rekordbox collection (master.db).
    Popup {
        id: rbDeleteDialog
        // ESC closes it.
        focus: true

        property var tracks: []
        readonly property int inRekordbox: tracks.filter(t => t.rekordbox).length

        function ask(list) {
            tracks = list || [];
            if (tracks.length > 0)
                open();
        }

        modal: true
        padding: Math.round(root.u * 1.2)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 30)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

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
                font.pixelSize: Math.round(root.f * 1.1)
                font.weight: Font.DemiBold
                text: rbDeleteDialog.tracks.length === 1 ? (rbDeleteDialog.inRekordbox === 1 ? "Delete this track from rekordbox?" : "Remove this track from FLXXX3?")
                    : "Delete " + rbDeleteDialog.tracks.length + " missing tracks?"
            }
            Text {
                color: root.textDim
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.8)
                maximumLineCount: 6
                text: rbDeleteDialog.tracks.slice(0, 5).map(t => (t.artist ? t.artist + " – " : "") + t.title).join("\n")
                    + (rbDeleteDialog.tracks.length > 5 ? "\n… and " + (rbDeleteDialog.tracks.length - 5) + " more" : "")
                width: parent.width
            }
            Text {
                color: root.textMain
                font.pixelSize: Math.round(root.f * 0.8)
                text: (rbDeleteDialog.inRekordbox > 0
                       ? (rbDeleteDialog.inRekordbox === 1 ? "The track in rekordbox is" : rbDeleteDialog.inRekordbox + " tracks in rekordbox are")
                         + " deleted from the rekordbox collection and from all playlists (with their cues). "
                         + "A backup of master.db is made first. It is written when rekordbox is closed."
                       : "")
                    + (rbDeleteDialog.tracks.length > rbDeleteDialog.inRekordbox
                       ? (rbDeleteDialog.inRekordbox > 0 ? "\n" : "")
                         + (rbDeleteDialog.tracks.length - rbDeleteDialog.inRekordbox === 1 ? "The track that is" : (rbDeleteDialog.tracks.length - rbDeleteDialog.inRekordbox) + " tracks that are")
                         + " only in FLXXX3 (not in rekordbox) " + (rbDeleteDialog.tracks.length - rbDeleteDialog.inRekordbox === 1 ? "is" : "are") + " taken out of FLXXX3."
                       : "")
                width: parent.width
                wrapMode: Text.Wrap
            }
            Row {
                anchors.right: parent.right
                spacing: Math.round(root.u * 0.5)

                DialogButton {
                    text: "Cancel"
                    onClicked: rbDeleteDialog.close()
                }
                DialogButton {
                    main: true
                    text: rbDeleteDialog.inRekordbox > 0 ? "Delete" : "Remove"
                    onClicked: {
                        Mixxx.PcSync.deleteTracks(rbDeleteDialog.tracks.map(t => t.id));
                        rbDeleteDialog.close();
                        root.refreshCheck();
                    }
                }
            }
        }
    }

    // PREPARATION: analyse again, or the beat grid of rekordbox again: asked before, the grid
    // that is there now is replaced.
    Popup {
        id: againDialog
        // ESC closes it.
        focus: true

        property var urls: []
        property bool back: false
        readonly property string what: urls.length === 1 ? "this track" : "these " + urls.length + " tracks"

        function ask(list, toRekordbox) {
            urls = list || [];
            back = toRekordbox;
            if (urls.length > 0)
                open();
        }

        modal: true
        padding: Math.round(root.u * 1.2)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 28)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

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
                font.pixelSize: Math.round(root.f * 1.1)
                font.weight: Font.DemiBold
                text: againDialog.back ? "Back to the beat grid of rekordbox?" : "Analyse " + againDialog.what + " again?"
                width: parent.width
                wrapMode: Text.Wrap
            }
            Text {
                color: root.textMain
                font.pixelSize: Math.round(root.f * 0.8)
                text: againDialog.back
                    ? "Beat grid, BPM and key of " + againDialog.what + " come from rekordbox again. The ones of FLXXX3 are lost, also a grid you moved by hand.\nCues, stars and comments stay."
                    : "FLXXX3 calculates beat grid, BPM and key new. They replace the present ones in FLXXX3, also a grid you moved by hand.\nCues, stars and comments stay, rekordbox is not changed."
                width: parent.width
                wrapMode: Text.Wrap
            }
            Row {
                anchors.right: parent.right
                spacing: Math.round(root.u * 0.5)

                DialogButton {
                    text: "Cancel"
                    onClicked: againDialog.close()
                }
                DialogButton {
                    main: true
                    text: againDialog.back ? "Back to rekordbox" : "Analyse again"
                    onClicked: {
                        const list = againDialog.urls;
                        againDialog.close();
                        if (againDialog.back)
                            Mixxx.Analysis.backToRekordbox(list);
                        else
                            Mixxx.Analysis.analyze(list, true);
                    }
                }
            }
        }
    }

    // Duplicates: remove one file, only from FLXXX3 or also from the disk (recycle bin).
    Popup {
        id: removeDialog
        // ESC closes it.
        focus: true

        property var files: []
        readonly property int inRekordbox: files.filter(f => f.rekordbox).length
        property string error: ""

        function ask(list) {
            files = list || [];
            error = "";
            if (files.length > 0)
                open();
        }
        function remove(fromDisk) {
            const result = Mixxx.PcSync.removeFiles(files.map(f => f.path), fromDisk);
            root.refreshCheck();
            if (result !== "") {
                error = result;
                return;
            }
            close();
        }

        modal: true
        padding: Math.round(root.u * 1.2)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 30)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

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
                font.pixelSize: Math.round(root.f * 1.1)
                font.weight: Font.DemiBold
                text: removeDialog.files.length === 1 ? "Remove this file?" : "Remove " + removeDialog.files.length + " files?"
            }
            Text {
                color: root.textDim
                elide: Text.ElideMiddle
                font.pixelSize: Math.round(root.f * 0.75)
                maximumLineCount: 6
                text: removeDialog.files.slice(0, 5).map(f => f.path || "").join("\n")
                    + (removeDialog.files.length > 5 ? "\n… and " + (removeDialog.files.length - 5) + " more" : "")
                width: parent.width
            }
            Text {
                color: root.textMain
                font.pixelSize: Math.round(root.f * 0.8)
                text: (removeDialog.files.length === 1 ? "Only from FLXXX3: the file stays on the disk" : "Only from FLXXX3: the files stay on the disk")
                    + (root.desktop && removeDialog.inRekordbox > 0 ? " and in rekordbox" : "") + ", FLXXX3 does not show "
                    + (removeDialog.files.length === 1 ? "it" : "them") + " any more.\n"
                    + (root.desktop ? "Delete " + (removeDialog.files.length === 1 ? "file: it goes" : "files: they go")
                                    + " into the Windows recycle bin (they can be brought back from there)."
                                    : "Delete " + (removeDialog.files.length === 1 ? "file: it is deleted" : "files: they are deleted")
                                    + " from this " + root.deviceName().toLowerCase() + " (they cannot be brought back).")
                    + (root.desktop && removeDialog.inRekordbox > 0 ? " rekordbox then misses " + (removeDialog.inRekordbox === 1 ? "this file." : removeDialog.inRekordbox + " of them.") : "")
                width: parent.width
                wrapMode: Text.Wrap
            }
            Text {
                color: "#ff6b6b"
                font.pixelSize: Math.round(root.f * 0.78)
                text: removeDialog.error
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
            }
            // Computer: in a row (Cancel at the left); phone: below each other (main on top).
            Grid {
                anchors.right: parent.right
                columns: root.desktop ? 3 : 1
                layoutDirection: Qt.RightToLeft
                spacing: Math.round(root.u * 0.5)
                width: root.desktop ? implicitWidth : parent.width

                DialogButton {
                    full: !root.desktop
                    main: true
                    text: "Only from FLXXX3"
                    onClicked: removeDialog.remove(false)
                }
                DialogButton {
                    full: !root.desktop
                    text: removeDialog.files.length === 1 ? "Delete file" : "Delete files"
                    onClicked: removeDialog.remove(true)
                }
                DialogButton {
                    full: !root.desktop
                    text: "Cancel"
                    onClicked: removeDialog.close()
                }
            }
        }
    }

    // Edit the infos of a track right in the library.
    Popup {
        id: infoDialog
        // ESC closes it.
        focus: true

        property var track: ({})
        readonly property var names: [{ id: "title", t: "Title" }, { id: "artist", t: "Artist" }, { id: "album", t: "Album" },
            { id: "genre", t: "Genre" }, { id: "comment", t: "Comment" }]

        function openFor(info, url) {
            track = Object.assign({}, info, { url: String(url || "") });
            open();
            for (let i = 0; i < names.length; ++i) {
                const item = infoRepeater.itemAt(i);
                if (item) {
                    item.initial = root.fieldOf(track, names[i].id);
                    item.field.text = item.initial;
                }
            }
            const first = infoRepeater.itemAt(0);
            if (first) {
                first.field.forceActiveFocus();
                first.field.selectAll();
            }
        }
        function save() {
            Qt.inputMethod.commit();
            for (let i = 0; i < names.length; ++i) {
                const item = infoRepeater.itemAt(i);
                if (!item)
                    continue;
                const text = (item.field.text + item.field.preeditText).trim();
                const name = names[i].id;
                // Only what was edited here (an untouched field never changes a value).
                if (text === item.initial.trim() || text === root.fieldOf(track, name))
                    continue;
                if (name === "comment")
                    Mixxx.TrackNotes.setComment(track, text);
                else
                    Mixxx.TrackNotes.setField(track, name, text);
            }
            close();
        }

        modal: true
        padding: Math.round(root.u * 1.2)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 26)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round(Math.max(root.u, (parent.height - height) / 3)) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }
        Overlay.modal: Rectangle {
            color: "#b0000000"
        }

        contentItem: Column {
            spacing: Math.round(root.u * 0.7)

            Text {
                color: root.textMain
                font.pixelSize: Math.round(root.f * 1.1)
                font.weight: Font.DemiBold
                text: "Edit info"
            }
            Repeater {
                id: infoRepeater

                model: infoDialog.names

                Column {
                    id: infoCell

                    required property var modelData
                    property alias field: infoField
                    // The text the field started with (see infoDialog.openFor()).
                    property string initial: ""

                    spacing: Math.round(root.u * 0.2)
                    width: parent ? parent.width : 0

                    Text {
                        color: root.textDim
                        font.pixelSize: Math.round(root.f * 0.7)
                        text: infoCell.modelData.t.toUpperCase()
                    }
                    TextField {
                        id: infoField

                        color: "#ffffff"
                        font.pixelSize: Math.round(root.f * 0.9)
                        inputMethodHints: Qt.ImhNoPredictiveText
                        selectByMouse: true
                        width: parent.width

                        background: Rectangle {
                            border.color: infoField.activeFocus ? root.accent : Qt.rgba(1, 1, 1, 0.15)
                            border.width: 1
                            color: Qt.rgba(1, 1, 1, 0.06)
                            radius: Math.round(root.u * 0.4)
                        }

                        onAccepted: infoDialog.save()
                    }
                }
            }
            Row {
                anchors.right: parent.right
                spacing: Math.round(root.u * 0.5)

                DialogButton {
                    text: "Cancel"
                    onClicked: infoDialog.close()
                }
                DialogButton {
                    main: true
                    text: "Save"
                    onClicked: infoDialog.save()
                }
            }
        }
    }

    // Deleting a playlist or folder (with everything inside).
    Popup {
        id: deleteDialog
        // ESC closes it.
        focus: true

        property var entry: null

        function ask(e) {
            entry = e;
            open();
        }

        modal: true
        padding: Math.round(root.u * 1.2)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 22)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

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
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 1.1)
                font.weight: Font.DemiBold
                text: "Delete “" + (deleteDialog.entry ? deleteDialog.entry.label : "") + "”?"
                width: parent.width
            }
            Text {
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.9)
                text: deleteDialog.entry && deleteDialog.entry.isFolder
                    ? "The folder and all playlists in it are deleted in rekordbox. The tracks stay in the collection."
                    : "The playlist is deleted in rekordbox. The tracks stay in the collection."
                width: parent.width
                wrapMode: Text.Wrap
            }
            Item {
                height: Math.round(root.u * 0.3)
                width: 1
            }
            Row {
                anchors.right: parent.right
                spacing: Math.round(root.u * 0.5)

                DialogButton {
                    text: "Cancel"
                    onClicked: deleteDialog.close()
                }
                DialogButton {
                    main: true
                    text: "Delete"
                    onClicked: {
                        const id = deleteDialog.entry.id;
                        if (root.pcPlaylist === "id:" + id) {
                            root.pcPlaylist = "";
                            root.detail = "";
                        }
                        Mixxx.PcSync.deletePlaylist(id);
                        deleteDialog.close();
                    }
                }
            }
        }
    }

    // "Add to playlist": every playlist with a tick where the track is in; a tap puts it in or
    // takes it out, the star makes a favourite (shown in the song screen).
    Popup {
        id: playlistPicker
        // ESC closes it.
        focus: true

        // One track or several (a tick: all of them are in the playlist).
        property var trackIds: []
        property string trackTitle: ""
        readonly property bool notInRekordbox: trackIds.some(id => id.startsWith("fx:"))
        // The list is built when the picker opens (and after a new playlist): a write to
        // rekordbox in between must not move it under the finger.
        property int listsRevision: 0
        readonly property var lists: {
            playlistPicker.listsRevision;
            return playlistPicker.opened ? Mixxx.PcSync.playlistList() : [];
        }
        readonly property var inLists: {
            root.listRevision;
            if (!playlistPicker.opened || trackIds.length === 0)
                return [];
            let common = Mixxx.PcSync.playlistsOfTrack(trackIds[0]);
            for (let i = 1; i < trackIds.length && common.length > 0; i++) {
                const of = Mixxx.PcSync.playlistsOfTrack(trackIds[i]);
                common = common.filter(p => of.indexOf(p) >= 0);
            }
            return common;
        }

        function openFor(ids, title) {
            trackIds = typeof ids === "string" ? [ids] : ids;
            trackTitle = title || "";
            open();
        }

        modal: true
        padding: Math.round(root.u * 0.6)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 24)
        height: Math.min(parent ? parent.height - 4 * root.u : 600, root.u * 34)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
            }
        }
        Overlay.modal: Rectangle {
            color: "#b0000000"
        }

        contentItem: Item {
            Column {
                id: pickerHead

                spacing: Math.round(root.u * 0.1)
                width: parent.width

                Text {
                    color: root.textMain
                    font.pixelSize: Math.round(root.f * 1.1)
                    font.weight: Font.DemiBold
                    leftPadding: Math.round(root.u * 0.6)
                    text: "Add to playlist"
                    topPadding: Math.round(root.u * 0.4)
                }
                Text {
                    bottomPadding: Math.round(root.u * (playlistPicker.notInRekordbox ? 0.15 : 0.5))
                    color: root.textDim
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(root.f * 0.8)
                    leftPadding: Math.round(root.u * 0.6)
                    rightPadding: Math.round(root.u * 0.6)
                    text: playlistPicker.trackTitle
                    width: parent.width
                }
                // A track rekordbox does not know yet: in the playlist here at once, in rekordbox
                // once it knows the file.
                Text {
                    bottomPadding: Math.round(root.u * 0.5)
                    color: root.accent
                    font.pixelSize: Math.round(root.f * 0.75)
                    leftPadding: Math.round(root.u * 0.6)
                    rightPadding: Math.round(root.u * 0.6)
                    text: "Not in rekordbox yet: it shows in the playlist here now and goes into the rekordbox playlist once rekordbox knows the file."
                    visible: playlistPicker.notInRekordbox
                    width: parent.width
                    wrapMode: Text.WordWrap
                }
            }
            ListView {
                id: pickerList

                anchors.bottom: pickerFoot.top
                anchors.top: pickerHead.bottom
                clip: true
                model: playlistPicker.lists
                width: parent.width

                delegate: Rectangle {
                    id: pickRow

                    required property var modelData
                    readonly property bool inside: playlistPicker.inLists.indexOf(Mixxx.PcSync.resolvePlaylistId(modelData.id)) >= 0
                    readonly property bool fav: !modelData.folder && root.isFavourite(modelData.id)

                    color: !modelData.folder && (pickTap.pressed || pickTap.containsMouse) ? "#2e2e38" : "transparent"
                    height: Math.round(root.u * 2.5)
                    radius: Math.round(root.u * 0.35)
                    width: ListView.view.width

                    Text {
                        id: pickCheck

                        anchors.left: parent.left
                        anchors.leftMargin: Math.round(root.u * 0.6) + pickRow.modelData.depth * Math.round(root.u * 1.2)
                        anchors.verticalCenter: parent.verticalCenter
                        color: pickRow.modelData.folder ? "#c98a1e" : (pickRow.inside ? root.accent : Qt.rgba(1, 1, 1, 0.3))
                        font.pixelSize: Math.round(root.f * (pickRow.modelData.folder ? 0.9 : 1.0))
                        text: pickRow.modelData.folder ? "" : (pickRow.inside ? "✓" : "○")
                        width: Math.round(root.u * 1.4)

                        // The folder of the library list.
                        Item {
                            anchors.verticalCenter: parent.verticalCenter
                            height: Math.round(root.u * 1.4)
                            visible: pickRow.modelData.folder
                            width: height
                            x: -Math.round(root.u * 0.1)

                            Rectangle {
                                color: "#c98a1e"
                                height: parent.height * 0.22
                                radius: height * 0.3
                                width: parent.width * 0.45
                                x: parent.width * 0.04
                                y: parent.height * 0.14
                            }
                            Rectangle {
                                color: root.accent
                                height: parent.height * 0.62
                                radius: parent.height * 0.08
                                width: parent.width * 0.92
                                x: parent.width * 0.04
                                y: parent.height * 0.26
                            }
                        }
                    }
                    Text {
                        anchors.left: pickCheck.right
                        anchors.leftMargin: Math.round(root.u * 0.3)
                        anchors.right: pickStar.left
                        anchors.rightMargin: Math.round(root.u * 0.4)
                        anchors.verticalCenter: parent.verticalCenter
                        color: pickRow.modelData.folder ? root.textDim : (pickRow.inside ? "#ffffff" : root.textMain)
                        elide: Text.ElideRight
                        font.pixelSize: Math.round(root.f * 0.92)
                        font.weight: pickRow.modelData.folder || pickRow.inside ? Font.DemiBold : Font.Normal
                        text: pickRow.modelData.name
                    }
                    MouseArea {
                        id: pickTap

                        anchors.fill: parent
                        enabled: !pickRow.modelData.folder
                        hoverEnabled: true
                        onClicked: {
                            if (pickRow.inside)
                                Mixxx.PcSync.removeTracksFromPlaylist(pickRow.modelData.id, playlistPicker.trackIds);
                            else if (Mixxx.PcSync.addTracksToPlaylist(pickRow.modelData.id, playlistPicker.trackIds) > 0)
                                root.rememberPlaylist(pickRow.modelData.id);
                        }
                    }
                    Text {
                        id: pickStar

                        anchors.right: parent.right
                        anchors.rightMargin: Math.round(root.u * 0.6)
                        anchors.verticalCenter: parent.verticalCenter
                        color: pickRow.fav ? root.accent : Qt.rgba(1, 1, 1, 0.25)
                        font.pixelSize: Math.round(root.f * 1.1)
                        text: pickRow.fav ? "★" : "☆"
                        visible: !pickRow.modelData.folder

                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -Math.round(root.u * 0.4)
                            onClicked: root.toggleFavourite(pickRow.modelData.id)
                        }
                    }
                }
            }
            Row {
                id: pickerFoot

                anchors.bottom: parent.bottom
                anchors.right: parent.right
                spacing: Math.round(root.u * 0.5)
                topPadding: Math.round(root.u * 0.5)

                DialogButton {
                    text: "New playlist"
                    onClicked: nameDialog.ask("playlist", "", "", "", playlistPicker.trackIds)
                }
                DialogButton {
                    main: true
                    text: "Done"
                    onClicked: playlistPicker.close()
                }
            }
        }
    }

    // Tag view: the field that is edited lies over its place in the list (the rows are built
    // anew after a change, the field stays).
    Item {
        id: tagEditor

        property string url: ""
        property string column: ""
        property int row: -1
        property string initial: ""
        property var info: null
        property bool busy: false
        readonly property bool changed: visible && tagField.text.trim() !== initial.trim()
        readonly property var cols: root.tagShown ? root.columns(pcTrackView.width) : null

        function edit(index, name) {
            if (busy || !commit())
                return;
            const song = root.simpleList[index];
            if (!song || song.url === "")
                return;
            info = song;
            row = index;
            url = song.url;
            column = name;
            initial = root.tagValue(song, name);
            tagField.text = initial;
            root.selectedUrl = song.url;
            root.selectedIndex = index;
            visible = true;
            pcTrackView.positionViewAtIndex(index, ListView.Contain);
            tagField.forceActiveFocus();
            tagField.selectAll();
        }
        // True: saved (or nothing to save).
        function commit() {
            if (!changed || busy)
                return true;
            const text = tagField.text.trim();
            busy = true;
            const ok = root.saveTag(info, column, text);
            if (ok)
                initial = text;
            busy = false;
            return ok;
        }
        function close() {
            visible = false;
            tagField.focus = false;
            url = "";
            row = -1;
            info = null;
        }
        // To another field: `rows` songs further, `fields` fields further.
        function go(rows, fields) {
            const names = root.tagColumns.filter(k => k !== "rating");
            let f = names.indexOf(column) + fields;
            let next = row + rows;
            if (f < 0) {
                f = names.length - 1;
                next -= 1;
            } else if (f >= names.length) {
                f = 0;
                next += 1;
            }
            // Before saving: which song that is (the list can be sorted anew then).
            const list = root.simpleList;
            while (list[next] && list[next].url === "")
                next += rows < 0 || (rows === 0 && fields < 0) ? -1 : 1;
            const target = list[next] ? list[next].url : "";
            if (!commit())
                return;
            if (target === "") {
                close();
                return;
            }
            const now = root.simpleList;
            // (A renamed file of the same song has another url: its row.)
            const at = now[next] && now[next].url === target ? next : now.findIndex(t => t.url === target);
            edit(at >= 0 ? at : next, names[f]);
        }
        function fileMoved(newUrl) {
            const now = newUrl(url);
            if (visible && now !== undefined) {
                url = now;
                info = Object.assign({}, info, { url: now });
                if (column === "file")
                    initial = root.tagValue({ url: now }, "file");
            }
        }
        // The rows were built anew: where is the song now?
        function follow() {
            if (!visible || busy)
                return;
            const list = root.simpleList;
            if (list[row] && list[row].url === url)
                return;
            const at = list.findIndex(t => t.url === url);
            if (at >= 0) {
                row = at;
                return;
            }
            // Another list: saved, then away.
            commit();
            close();
        }

        anchors.fill: pcTrackView
        clip: true
        visible: false
        z: pcTrackView.z + 1

        Connections {
            function onRowsChanged() {
                // (After a rename the new url comes in the same moment.)
                Qt.callLater(tagEditor.follow);
            }

            target: pcTrackView
        }
        Connections {
            function onTagShownChanged() {
                if (!root.tagShown)
                    tagEditor.close();
            }
            function onLibraryBlockedChanged() {
                // A menu or a dialog is over the list.
                if (root.libraryBlocked && tagEditor.visible && tagEditor.commit())
                    tagEditor.close();
            }

            target: root
        }
        TextField {
            id: tagField

            color: "#ffffff"
            font.pixelSize: Math.round(root.lf * 0.78)
            height: root.tableRowHeight
            leftPadding: Math.round(root.u * 0.6)
            rightPadding: Math.round(root.u * 0.3)
            selectByMouse: true
            selectedTextColor: "#111111"
            selectionColor: root.accent
            verticalAlignment: TextInput.AlignVCenter
            // A narrow column (the year) gives the field some more room.
            width: tagEditor.cols ? Math.min(Math.max(tagEditor.cols[tagEditor.column] || 0, Math.round(root.lu * 5)), parent.width - x) : 0
            x: tagEditor.cols ? tagEditor.cols[tagEditor.column + "X"] || 0 : 0
            y: tagEditor.row * root.tableRowHeight - (pcTrackView.contentY - pcTrackView.originY)

            background: Rectangle {
                border.color: root.accent
                border.width: Math.max(1, Math.round(root.u * 0.1))
                color: "#26262e"
                radius: Math.round(root.lu * 0.2)
            }

            Keys.onPressed: event => {
                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Down)
                    tagEditor.go(1, 0);
                else if (event.key === Qt.Key_Up)
                    tagEditor.go(-1, 0);
                else if (event.key === Qt.Key_Backtab || (event.key === Qt.Key_Tab && event.modifiers & Qt.ShiftModifier))
                    tagEditor.go(0, -1);
                else if (event.key === Qt.Key_Tab)
                    tagEditor.go(0, 1);
                else if (event.key === Qt.Key_Escape)
                    tagEditor.close();
                else
                    return;
                event.accepted = true;
            }
            // A click somewhere else saves as well; what cannot be saved stays open.
            onActiveFocusChanged: {
                if (!activeFocus && tagEditor.visible && !tagEditor.busy && tagEditor.commit())
                    tagEditor.close();
            }
        }
    }

    // "Read tags again": how far it is and what came out (only shown, takes no input).
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.barHeight + (root.selecting ? selectBar.height : (miniPlayer.visible ? miniPlayer.height : 0) + root.navInset) + root.u
        border.color: Qt.rgba(1, 1, 1, 0.12)
        border.width: 1
        color: "#e626262e"
        height: tagNoteLabel.implicitHeight + Math.round(root.u * 0.9)
        radius: height / 2
        visible: root.tagNote !== "" && !root.nowPlayingOpen
        width: Math.min(parent.width - 2 * root.u, tagNoteLabel.implicitWidth + Math.round(root.u * 2))
        z: 21

        Text {
            id: tagNoteLabel

            anchors.centerIn: parent
            color: root.textMain
            elide: Text.ElideRight
            font.pixelSize: Math.round(root.f * 0.78)
            text: root.tagNote
            width: Math.min(implicitWidth, parent.width - Math.round(root.u * 1.6))
        }
    }

    // Playlist changes that are not in rekordbox yet (a tap after an error tries again).
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.barHeight + (root.selecting ? selectBar.height : (miniPlayer.visible ? miniPlayer.height : 0) + root.navInset) + root.u
        color: "#e626262e"
        border.color: Mixxx.PcSync.changesState === "confirm" ? root.accent : Mixxx.PcSync.changesState !== "" && Mixxx.PcSync.changesState !== "waiting" && Mixxx.PcSync.changesState !== "sending" ? "#ff6b6b" : Qt.rgba(1, 1, 1, 0.12)
        border.width: 1
        height: changesLabel.implicitHeight + Math.round(root.u * 0.9)
        radius: height / 2
        // Phone: changes wait for the next sync all the time; that is told in the sync window,
        // here only (and shortly) what went wrong. It lay over the songs of the list.
        // Computer: only while an export runs or went wrong (the waiting changes are listed in
        // ADVANCED SETTINGS > LIBRARY).
        visible: root.changesText !== "" && !root.libraryCovered && !root.nowPlayingOpen && (Mixxx.PcSync.serverAvailable ? Mixxx.PcSync.changesState !== "" && Mixxx.PcSync.changesState !== "confirm" : changesProblem.running)
        width: Math.min(parent.width - 2 * root.u, changesLabel.implicitWidth + Math.round(root.u * 2))
        z: 20

        Timer {
            id: changesProblem

            readonly property string state: Mixxx.PcSync.changesState

            interval: 6000
            onStateChanged: {
                if (state !== "" && state !== "waiting" && state !== "sending")
                    restart();
                else
                    stop();
            }
        }
        Text {
            id: changesLabel

            anchors.centerIn: parent
            color: root.textMain
            elide: Text.ElideRight
            font.pixelSize: Math.round(root.f * 0.78)
            text: root.changesText
            width: Math.min(implicitWidth, parent.width - Math.round(root.u * 1.6))
        }
        MouseArea {
            anchors.fill: parent
            onClicked: Mixxx.PcSync.changesState === "confirm" ? reviewDialog.open() : Mixxx.PcSync.writeChangesNow()
        }
    }

    // Computer: unusually many changes for master.db (or a big deletion): written only after
    // an OK here. They can all be looked at first.
    Connections {
        function onChangesChanged() {
            // Computer: the export is started in ADVANCED SETTINGS > LIBRARY, the list is there.
            if (Mixxx.PcSync.changesState === "confirm" && root.visible && !reviewDialog.opened && !Mixxx.PcSync.serverAvailable)
                reviewDialog.open();
        }

        target: Mixxx.PcSync
    }
    Popup {
        id: reviewDialog
        // ESC closes it ("Later").
        focus: true

        property bool showAll: false
        property var lines: []

        modal: true
        padding: Math.round(root.u * 1.2)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 700, root.u * 30)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0
        onOpened: {
            showAll = false;
            lines = Mixxx.PcSync.changeDescriptions();
        }

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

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
                font.pixelSize: Math.round(root.f * 1.1)
                font.weight: Font.DemiBold
                text: "Many changes for rekordbox"
                width: parent.width
            }
            Text {
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.9)
                text: reviewDialog.lines.length + (reviewDialog.lines.length === 1 ? " change waits" : " changes wait")
                    + " to be written into the rekordbox library (master.db). "
                    + (Mixxx.PcSync.changesWeight > reviewDialog.lines.length * 2 ? "It takes many tracks out of playlists" : "That is more than usual")
                    + " – please check before it is written. A backup of master.db is made before."
                width: parent.width
                wrapMode: Text.Wrap
            }
            Text {
                color: root.accent
                font.pixelSize: Math.round(root.f * 0.85)
                text: reviewDialog.showAll ? "Hide the changes" : "Show all changes"

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: reviewDialog.showAll = !reviewDialog.showAll
                }
            }
            Rectangle {
                color: "#16161b"
                height: reviewDialog.showAll ? Math.min(changeList.contentHeight + Math.round(root.u * 0.8), Math.round(root.u * 16)) : 0
                radius: Math.round(root.u * 0.4)
                visible: reviewDialog.showAll
                width: parent.width

                ListView {
                    id: changeList

                    anchors.fill: parent
                    anchors.margins: Math.round(root.u * 0.4)
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    model: reviewDialog.lines

                    delegate: Text {
                        required property int index
                        required property string modelData

                        color: modelData.startsWith("Delete") ? "#ff8a8a" : root.textMain
                        elide: Text.ElideRight
                        font.pixelSize: Math.round(root.f * 0.75)
                        text: (index + 1) + ".  " + modelData
                        topPadding: 2
                        bottomPadding: 2
                        width: ListView.view ? ListView.view.width : 0
                    }
                }
            }
            Item {
                height: Math.round(root.u * 0.3)
                width: 1
            }
            // Computer: in a row; phone: below each other (main on top).
            Grid {
                anchors.right: parent.right
                columns: root.desktop ? 3 : 1
                layoutDirection: Qt.RightToLeft
                spacing: Math.round(root.u * 0.5)
                width: root.desktop ? implicitWidth : parent.width

                DialogButton {
                    full: !root.desktop
                    main: true
                    text: "Write to rekordbox"
                    onClicked: {
                        reviewDialog.close();
                        Mixxx.PcSync.confirmChanges();
                    }
                }
                DialogButton {
                    full: !root.desktop
                    text: "Later"
                    onClicked: reviewDialog.close()
                }
                DialogButton {
                    full: !root.desktop
                    text: "Discard all"
                    onClicked: {
                        reviewDialog.close();
                        Mixxx.PcSync.discardChanges();
                        root.listRevision++;
                    }
                }
            }
        }
    }

    // ---- the question before the app closes (BACK at the top, menu > Beenden) ----
    // PREPARATION with DUAL: the chosen deck plays.
    Popup {
        id: loadDialog

        property var load: null

        function ask(load) {
            loadDialog.load = load;
            loadDialog.open();
        }
        function confirm() {
            const load = loadDialog.load;
            loadDialog.close();
            if (!load)
                return;
            root.loadConfirmed = true;
            try {
                load();
            } finally {
                root.loadConfirmed = false;
            }
        }

        focus: true
        modal: true
        padding: Math.round(root.u * 1.2)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 22)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(root.u * 0.9)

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
                text: "Deck " + (root.activeGroup === "[Channel2]" ? "2" : "1") + " is playing"
            }
            Text {
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.9)
                text: "Load the new track into it anyway?"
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

                DialogButton {
                    text: "Cancel"
                    onClicked: loadDialog.close()
                }
                DialogButton {
                    main: true
                    text: "Load"
                    onClicked: loadDialog.confirm()
                }
            }
        }
    }
    Popup {
        // ESC closes it (keyboard focus while open).
        focus: true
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
                text: "Quit FLXXX3?"
            }
            Text {
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.9)
                text: "Playback will stop."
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
                    model: [{ t: "Cancel", a: "cancel" }, { t: "Quit", a: "quit" }]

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
        // ESC closes it (keyboard focus while open).
        focus: true
        id: folderDialog

        // "list" or "browse"
        property string page: "list"
        property var folders: []
        property string path: ""
        property var subFolders: []
        property string message: ""
        readonly property var ownStorage: Mixxx.DeviceStatus.tabletInfo()

        // Chosen folders: in the list to remove them, in the browser to add them (several at
        // once, also from different places).
        property var selected: []
        property bool removeArmed: false

        function openList() {
            folderDialog.page = "list";
            folderDialog.selected = [];
            folderDialog.removeArmed = false;
            folderDialog.message = "";
            folderDialog.folders = Mixxx.Library.libraryDirectories();
            // The computer has its own window for it, with the same work behind it.
            if (root.desktop)
                sourceDialog.open();
            else
                folderDialog.open();
        }
        function browse(path) {
            if (folderDialog.page !== "browse")
                folderDialog.selected = [];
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
        function toggle(path) {
            const i = folderDialog.selected.indexOf(path);
            folderDialog.selected = i >= 0 ? folderDialog.selected.filter(p => p !== path) : folderDialog.selected.concat([path]);
            folderDialog.removeArmed = false;
        }
        // Something takes a moment (adding folders): shown in the dialog at once.
        property bool busy: false
        Timer {
            id: addLater

            interval: 60
            onTriggered: folderDialog.addSelectedNow()
        }
        // Adds the chosen folders (none chosen: the open folder). The dialog first shows that
        // it works, then the folders are added.
        function addSelected() {
            folderDialog.busy = true;
            folderDialog.message = "Adding …";
            // A moment later: the dialog is drawn with the bar first.
            addLater.restart();
        }
        function addSelectedNow() {
            folderDialog.busy = false;
            const paths = folderDialog.selected.length > 0 ? folderDialog.selected : [folderDialog.path];
            let added = 0;
            let already = 0;
            for (const path of paths) {
                // 0 = added, 1 = already in the library
                // (Names with # or % too.)
                const place = encodeURI(path).replace(/#/g, "%23").replace(/\?/g, "%3F");
                const result = Mixxx.Library.addSource((path.startsWith("/") ? "file://" : "file:///") + place);
                if (result === 0)
                    added++;
                else if (result === 1)
                    already++;
            }
            if (added > 0) {
                Mixxx.Library.rescanLibrary();
                folderDialog.openList();
                root.libraryChanged();
            } else if (already > 0) {
                folderDialog.message = already === 1 ? "This folder is already added." : "These folders are already added.";
            } else {
                folderDialog.message = "These folders cannot be added.";
            }
        }
        // Removes the chosen folders from the library (the files stay); asks first.
        function removeSelected() {
            if (!folderDialog.removeArmed) {
                folderDialog.removeArmed = true;
                return;
            }
            for (const path of folderDialog.selected)
                Mixxx.Library.removeLibraryDirectory(path);
            folderDialog.openList();
            root.libraryChanged();
        }

        modal: true
        padding: Math.round(root.u * 1.0)
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 2 * root.u : 600, root.u * 30)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        // Small window: further up, so that the buttons at the bottom stay in it.
        y: parent ? Math.round(Math.max(root.u * 0.5, Math.min(parent.height * 0.12, parent.height - height - root.u * 0.5))) : 0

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
            id: folderColumn

            // Everything except the list of the folders, which gets the rest of the window.
            readonly property real othersHeight: {
                let sum = 0;
                for (const item of folderColumn.children) {
                    if (item !== folderList && item.visible && item.height > 0)
                        sum += item.height + folderColumn.spacing;
                }
                return sum;
            }
            readonly property real listSpace: folderDialog.parent ? folderDialog.parent.height - root.u - 2 * folderDialog.padding - folderColumn.othersHeight : 0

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
                    text: folderDialog.page === "list" ? "Music folders" : (folderDialog.path === folderDialog.ownStorage.path ? root.deviceName() : folderDialog.path.substring(folderDialog.path.lastIndexOf("/") + 1))
                    width: parent.width - Math.round(root.u * 2)
                }
            }
            Text {
                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.8)
                text: folderDialog.page === "list"
                      ? (folderDialog.folders.length === 0 ? "No folder yet. Add the folder with your music."
                         : root.oneLibrary && root.desktop ? "These folders are your library. rekordbox adds what it knows about their files (beat grid, cues, stars, playlists)."
                         : root.oneLibrary ? "These folders are your library. Tracks of the PC (Connect to PC) that are found here bring what rekordbox knows (beat grid, cues, stars, playlists)."
                         : "FLXXX3 reads these folders as source " + root.deviceName() + ".")
                      : "Checkbox: select folders (several possible). Name: open folder."
                width: parent.width
                wrapMode: Text.Wrap
            }
            // Computer with rekordbox: what is not in both.
            Text {
                // Fewer lines in a small window.
                readonly property int lines: folderDialog.parent && folderDialog.parent.height < root.u * 50 ? 2 : 6

                color: root.textDim
                font.pixelSize: Math.round(root.f * 0.72)
                text: Mixxx.PcSync.outsideCount + " rekordbox tracks are not in these folders (they show only in playlists):\n"
                    + Mixxx.PcSync.outsideFolders.slice(0, lines).join("\n")
                    + (Mixxx.PcSync.outsideFolders.length > lines ? "\n… and " + (Mixxx.PcSync.outsideFolders.length - lines) + " more folders" : "")
                    + (Mixxx.PcSync.ownCount > 0 ? "\n" + Mixxx.PcSync.ownCount + " tracks of these folders are not in rekordbox (FLXXX3 analyses them itself)." : "")
                visible: root.oneLibrary && folderDialog.page === "list" && (Mixxx.PcSync.outsideCount > 0 || Mixxx.PcSync.ownCount > 0)
                width: parent.width
                wrapMode: Text.Wrap
            }
            Row {
                spacing: Math.round(root.u * 0.3)
                visible: root.oneLibrary && folderDialog.page === "list"

                DialogButton {
                    text: "Check library …"
                    onClicked: {
                        folderDialog.close();
                        root.openCheck("missing");
                    }
                }
                DialogButton {
                    text: "Find duplicates …"
                    onClicked: {
                        folderDialog.close();
                        root.openCheck("dupes");
                    }
                }
            }
            // Phone: a USB stick opens as its own source; back to the library from here too.
            Flow {
                spacing: Math.round(root.u * 0.3)
                visible: !root.desktop && folderDialog.page === "list" && (!root.pcSource || sourceMenu.sources.some(x => x.kind === "USB1" || x.kind === "USB2"))
                width: parent.width

                DialogButton {
                    main: true
                    text: "Back to the library"
                    visible: !root.pcSource
                    onClicked: {
                        folderDialog.close();
                        root.setPcSource(true);
                        Qt.callLater(() => root.selectTab("tracks"));
                    }
                }
                Repeater {
                    model: sourceMenu.sources.filter(x => x.kind === "USB1" || x.kind === "USB2")

                    DialogButton {
                        required property var modelData

                        text: "Open " + modelData.t
                        onClicked: {
                            folderDialog.close();
                            root.setPcSource(false);
                            root.host.chooseSource(modelData.kind, modelData.t);
                            Qt.callLater(() => root.selectTab(root.tab));
                        }
                    }
                }
            }
            ListView {
                id: folderList

                clip: true
                height: Math.round(Math.min(contentHeight, root.u * 16, Math.max(root.u * 2.8, folderColumn.listSpace)))
                model: folderDialog.page === "list" ? folderDialog.folders : folderDialog.subFolders
                width: parent.width

                delegate: Rectangle {
                    id: folderRow

                    required property var modelData
                    readonly property string text: folderDialog.page === "list" ? String(modelData.path || modelData) : String(modelData)
                    readonly property string fullPath: folderDialog.page === "list" ? text : folderDialog.path + "/" + text
                    readonly property bool chosen: folderDialog.selected.indexOf(fullPath) >= 0

                    color: folderRowTap.pressed ? "#2e2e38" : (chosen ? "#2a2230" : "transparent")
                    height: Math.round(root.u * 2.8)
                    radius: Math.round(root.u * 0.4)
                    width: ListView.view.width

                    // Check box: chooses the folder.
                    Rectangle {
                        id: folderCheck

                        border.color: folderRow.chosen ? root.accent : "#5a5a66"
                        border.width: Math.max(1, Math.round(root.u * 0.12))
                        color: folderRow.chosen ? root.accent : "transparent"
                        height: Math.round(root.u * 1.5)
                        radius: Math.round(root.u * 0.3)
                        width: height

                        anchors {
                            left: parent.left
                            leftMargin: Math.round(root.u * 0.5)
                            verticalCenter: parent.verticalCenter
                        }
                        Text {
                            anchors.centerIn: parent
                            color: "#000000"
                            font.pixelSize: Math.round(root.f * 0.85)
                            font.weight: Font.Bold
                            text: "✓"
                            visible: folderRow.chosen
                        }
                    }
                    Text {
                        color: root.textMain
                        elide: folderDialog.page === "list" ? Text.ElideLeft : Text.ElideRight
                        font.pixelSize: Math.round(root.f * 0.9)
                        text: folderRow.text
                        verticalAlignment: Text.AlignVCenter

                        anchors {
                            bottom: parent.bottom
                            left: folderCheck.right
                            leftMargin: Math.round(root.u * 0.6)
                            right: folderSongs.left
                            rightMargin: Math.round(root.u * 0.4)
                            top: parent.top
                        }
                    }
                    // Music folders: how many songs are in it.
                    Text {
                        id: folderSongs

                        color: root.textDim
                        font.pixelSize: Math.round(root.f * 0.72)
                        text: folderDialog.page === "list" && root.pcSource ? root.folderTrackCount(folderRow.text) + " songs" : ""
                        width: text !== "" ? implicitWidth + Math.round(root.u * 0.4) : 0

                        anchors {
                            right: openArrow.left
                            verticalCenter: parent.verticalCenter
                        }
                    }
                    // Browser: the arrow (and the name) goes into the folder.
                    Text {
                        id: openArrow

                        color: root.textDim
                        font.pixelSize: Math.round(root.f * 1.2)
                        text: "›"
                        visible: folderDialog.page === "browse"
                        width: visible ? implicitWidth : 0

                        anchors {
                            right: parent.right
                            rightMargin: Math.round(root.u * 0.7)
                            verticalCenter: parent.verticalCenter
                        }
                    }
                    MouseArea {
                        id: folderRowTap

                        anchors.fill: parent
                        onClicked: mouse => {
                            // List: the whole row chooses. Browser: the box chooses, the rest
                            // opens the folder.
                            if (folderDialog.page === "list" || mouse.x < folderCheck.x + folderCheck.width + root.u * 0.6)
                                folderDialog.toggle(folderRow.fullPath);
                            else
                                folderDialog.browse(folderRow.fullPath);
                        }
                    }
                }
            }
            // Adding or reading the folders: a running bar and what is going on.
            Column {
                spacing: Math.round(root.u * 0.3)
                visible: folderDialog.busy || Mixxx.Library.libraryScanActive || root.matching
                width: parent.width

                Text {
                    color: root.textMain
                    font.pixelSize: Math.round(root.f * 0.8)
                    text: folderDialog.busy ? "Adding the folders …"
                        : Mixxx.Library.libraryScanActive ? "Reading the music folders …" + (scanCard.count > 0 ? "  " + scanCard.count + " new tracks" : "")
                        : "Finding the tracks of the PC …"
                    width: parent.width
                    wrapMode: Text.Wrap
                }
                Rectangle {
                    clip: true
                    color: Qt.rgba(1, 1, 1, 0.1)
                    height: Math.max(2, Math.round(root.u * 0.25))
                    radius: height / 2
                    width: parent.width

                    Rectangle {
                        id: folderBusyBar

                        color: root.accent
                        height: parent.height
                        radius: height / 2
                        width: parent.width * 0.3

                        SequentialAnimation on x {
                            loops: Animation.Infinite
                            running: folderBusyBar.parent.parent.visible

                            NumberAnimation {
                                duration: 900
                                easing.type: Easing.InOutQuad
                                from: -folderBusyBar.width
                                to: folderBusyBar.parent.width
                            }
                        }
                    }
                }
                Text {
                    color: root.textDim
                    elide: Text.ElideMiddle
                    font.pixelSize: Math.round(root.f * 0.68)
                    text: Mixxx.Library.libraryScanActive ? scanCard.file : ""
                    visible: text !== ""
                    width: parent.width
                }
            }
            Text {
                color: folderDialog.removeArmed ? "#ff9a6a" : root.textDim
                font.pixelSize: Math.round(root.f * 0.8)
                text: folderDialog.removeArmed ? "Tap again to remove (the files stay)."
                    : folderDialog.message !== "" ? folderDialog.message
                    : folderDialog.selected.length > 0 ? folderDialog.selected.length + (folderDialog.selected.length === 1 ? " folder selected" : " folders selected")
                    : ""
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
            }
            Flow {
                layoutDirection: Qt.RightToLeft
                spacing: Math.round(root.u * 0.5)
                width: parent.width

                Repeater {
                    model: folderDialog.page === "list"
                           ? (folderDialog.selected.length > 0
                              ? [{ t: folderDialog.removeArmed ? "Really remove" : "Remove " + folderDialog.selected.length, a: "remove" }, { t: "Deselect", a: "none" }]
                              : (root.desktop && Qt.platform.os === "windows"
                                 ? [{ t: "Add folders …", a: "explorer" }, { t: "Browse here", a: "add" }]
                                 : [{ t: "Add folder", a: "add" }])
                                // New and moved files of the folders (not without a folder).
                                .concat(folderDialog.folders.length > 0 ? [{ t: Mixxx.Library.libraryScanActive ? "Scanning …" : "Rescan", a: "rescan" }] : [])
                                .concat([{ t: "Close", a: "close" }]))
                           : [{ t: folderDialog.selected.length > 0 ? "Add " + folderDialog.selected.length : "Use this folder", a: "take" }, { t: "Cancel", a: "list" }]

                    Rectangle {
                        required property var modelData
                        readonly property bool main: modelData.a === "explorer" || (modelData.a === "add" && !(root.desktop && Qt.platform.os === "windows")) || modelData.a === "take" || modelData.a === "remove"

                        color: modelData.a === "remove" ? (folderButtonTap.pressed ? "#8a2e38" : "#b33a46")
                             : main ? (folderButtonTap.pressed ? Qt.darker(root.accent, 1.2) : root.accent) : (folderButtonTap.pressed ? "#33333d" : "transparent")
                        height: Math.round(root.u * 2.4)
                        radius: height / 2
                        width: folderButtonText.implicitWidth + Math.round(root.u * 2)

                        Text {
                            id: folderButtonText

                            anchors.centerIn: parent
                            color: parent.modelData.a === "remove" ? "#ffffff" : parent.main ? "#111111" : "#e0e0e6"
                            font.pixelSize: Math.round(root.f * 0.9)
                            font.weight: parent.main ? Font.DemiBold : Font.Normal
                            text: parent.modelData.t
                        }
                        MouseArea {
                            id: folderButtonTap

                            anchors.fill: parent
                            onClicked: {
                                const a = parent.modelData.a;
                                if (a === "close")
                                    folderDialog.close();
                                else if (a === "rescan")
                                    // Later, from the page: the text of the button changes.
                                    Qt.callLater(() => root.menuAction("rescan"));
                                else if (a === "explorer")
                                    // Later, from the page: choosing rebuilds these buttons.
                                    Qt.callLater(root.pickMusicFolders);
                                else if (a === "add")
                                    folderDialog.browse(folderDialog.ownStorage.path);
                                else if (a === "list")
                                    folderDialog.openList();
                                else if (a === "remove")
                                    folderDialog.removeSelected();
                                else if (a === "none") {
                                    folderDialog.selected = [];
                                    folderDialog.removeArmed = false;
                                } else
                                    folderDialog.addSelected();
                            }
                        }
                    }
                }
            }
        }
    }
    // Library folders were added or removed: show the device's tracks again (after the scan).
    // Phone: the files are being matched with the tracks of the PC (after a scan).
    property bool matching: false
    Timer {
        id: matchLater

        interval: 60
        onTriggered: {
            // The scan at the start: nothing new, nothing to do. Otherwise the songs are found
            // again, but an open playlist, the search or a place in the list stays.
            const atStart = Mixxx.Library.lastScanAutomatic;
            if (!atStart || Mixxx.Library.lastScanChanges > 0) {
                if (!Mixxx.PcSync.serverAvailable)
                    Mixxx.PcSync.rematch();
                if (root.visible && root.host && root.host.chosenSource === "TABLET"
                        && (!atStart || (!root.pcSource && root.detail === "" && !root.searchOpen)))
                    Qt.callLater(() => root.selectTab(root.tab));
            }
            root.matching = false;
        }
    }
    function libraryChanged() {
        if (!root.host)
            return;
        if (root.oneLibrary) {
            Qt.callLater(() => root.selectTab(root.tab));
            return;
        }
        root.host.chooseSource("TABLET", root.deviceName());
        Qt.callLater(() => root.selectTab(root.tab));
    }
    Connections {
        // The scan of new folders ended: show the tracks it found.
        function onLibraryScanActiveChanged() {
            if (Mixxx.Library.libraryScanActive)
                return;
            // New or moved files: find the tracks of the computer among them again. Shown first
            // ("Finding the tracks of the PC …"), then the work.
            scanCard.startScan = false;
            root.matching = !Mixxx.PcSync.serverAvailable;
            matchLater.restart();
        }

        target: Mixxx.Library
        ignoreUnknownSignals: true
    }
}
