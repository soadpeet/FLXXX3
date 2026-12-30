import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls 2.12
import "Kit.js" as Kit
import "." as DJ

// NORMALIZE / CONVERT (computer, PREPARATION, sidebar): one window for both. It is empty at first:
// songs and whole folders are dropped into it (left), on the right is what happens with them:
// - the format: every song keeps its own, or all get the chosen one (MP3s only if wanted),
// - normalize: the loudest drop of every song gets the same loudness, always -8 LUFS at first,
// - where: new files in another folder (the songs stay as they are), or the songs themselves
//   (same format only; the originals are kept and can be brought back).
// See QmlNormalizerProxy (apply() for the songs themselves, convert() for new files).
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Item {
    id: root

    required property var player
    readonly property bool opened: popup.opened
    readonly property bool busy: Mixxx.Normalizer.running !== ""
    // Files are being written: nothing may be changed now. (Measuring only reads.)
    readonly property bool locked: busy && Mixxx.Normalizer.running !== "measuring"
    // The songs in the window, and the folder each of them was dropped with (url -> folder).
    property var urls: []
    property var bases: ({})
    property var rows: []
    // Which rows are shown: "all", "todo", "done", "no".
    property string filter: "all"
    // Songs the user has taken out (url -> true).
    property var skipped: ({})
    // "same" (every song keeps its format), "aif", "wav", "flac", "mp3".
    property string format: "same"
    // MP3s stay MP3s when the others become AIFF, WAV or FLAC.
    property bool keepMp3: true
    readonly property real standardTarget: -8
    property bool normalize: true
    property real target: standardTarget
    // The songs themselves are changed (else: new files in `folder`).
    property bool inPlace: false
    readonly property bool changeSongs: inPlace && format === "same"
    property string folder: ""
    // The question before songs are changed ("normalize", "undo", or "").
    property string question: ""
    property string error: ""
    // Songs came while something was running: they are measured after it.
    property bool measureNext: false
    readonly property bool nothingToDo: format === "same" && !normalize
    readonly property var chosen: root.nothingToDo ? [] : root.rows.filter(r => root.canDo(r) && !root.skipped[r.url])
    readonly property int unmeasured: root.changeSongs ? root.rows.filter(r => r.state === "open").length : 0
    readonly property var counts: {
        const count = { all: root.rows.length, todo: 0, done: 0, no: 0 };
        for (const r of root.rows)
            count[root.groupOf(r)]++;
        return count;
    }
    readonly property var shownRows: root.filter === "all" ? root.rows : root.rows.filter(r => root.groupOf(r) === root.filter)
    // The new files are in a music folder: they come into the library.
    readonly property bool inLibrary: root.folder !== "" && root.musicFolders().some(f => (root.folder + "/").toLowerCase().startsWith(f.toLowerCase() + "/"))
    // (Later: the next run may start there, and `busy` is still being changed here.)
    onBusyChanged: {
        if (!root.busy)
            Qt.callLater(root.afterRun);
    }

    function afterRun() {
        if (busy)
            return;
        refresh();
        if (measureNext)
            measure();
    }
    function open() {
        if (!busy) {
            // Always the same start, whatever it was the last time.
            normalize = true;
            target = standardTarget;
        }
        format = Mixxx.Config.androidSetting("convert_format", "same");
        keepMp3 = Mixxx.Config.androidSetting("convert_keep_mp3", "1") === "1";
        inPlace = Mixxx.Config.androidSetting("convert_in_place", "0") === "1";
        folder = Mixxx.Config.androidSetting("convert_folder", "");
        if (!busy)
            clear();
        popup.open();
    }
    function close() {
        popup.close();
    }
    function clear() {
        urls = [];
        bases = {};
        skipped = {};
        filter = "all";
        question = "";
        error = "";
        Mixxx.Normalizer.measure([]); // (the result of the last run is not shown any more)
        refresh();
    }
    function musicFolders() {
        return Mixxx.Library.libraryDirectories().map(d => String(d && d.path !== undefined ? d.path : d).replace(/\\/g, "/").replace(/\/+$/, ""));
    }
    // Which group a row is in.
    function groupOf(row) {
        return row.state === "no" ? "no" : row.state === "ok" || row.state === "there" ? "done" : "todo";
    }
    function canDo(row) {
        return row.state === "change" || row.state === "convert";
    }

    // ---- songs come in ----
    // Files and folders, as they were dropped (urls) or picked (paths).
    function addPlaces(places) {
        const list = [];
        for (let i = 0; i < places.length; i++)
            list.push(places[i]);
        add(Mixxx.Normalizer.musicFrom(list));
    }
    function addSelected() {
        add(player.selectedTracks().map(t => ({ url: String(t.url || ""), base: "" })));
    }
    function add(songs) {
        if (locked)
            return;
        const seen = {};
        for (const url of urls)
            seen[url.toLowerCase()] = true;
        const list = urls.slice();
        const from = Object.assign({}, bases);
        let found = 0;
        for (const s of songs) {
            if (s.url === "")
                continue;
            found++;
            if (seen[s.url.toLowerCase()])
                continue;
            seen[s.url.toLowerCase()] = true;
            list.push(s.url);
            if (s.base !== "")
                from[s.url] = s.base;
        }
        question = "";
        error = found === 0 ? "No songs in there." : "";
        if (list.length === urls.length)
            return;
        filter = "all";
        bases = from;
        urls = list;
        refresh();
        measure();
    }
    function measure() {
        if (busy) {
            measureNext = true;
            return;
        }
        measureNext = false;
        if (normalize && urls.length > 0)
            Mixxx.Normalizer.measure(urls);
    }

    // ---- what to do ----
    function pickTarget() {
        const picked = Mixxx.PcSync.pickFolder("Folder for the new files", folder);
        if (picked === "")
            return;
        folder = picked.replace(/\\/g, "/");
        Mixxx.Config.setAndroidSetting("convert_folder", folder);
        changed();
    }
    function setFormat(which) {
        format = which;
        Mixxx.Config.setAndroidSetting("convert_format", which);
        changed();
    }
    function setKeepMp3(on) {
        keepMp3 = on;
        Mixxx.Config.setAndroidSetting("convert_keep_mp3", on ? "1" : "0");
        changed();
    }
    function setNormalize(on) {
        normalize = on;
        changed();
        measure();
    }
    function setInPlace(on) {
        inPlace = on;
        Mixxx.Config.setAndroidSetting("convert_in_place", on ? "1" : "0");
        changed();
    }
    function setTarget(value) {
        target = Math.max(-16, Math.min(-5, value));
        changed();
    }
    function changed() {
        question = "";
        error = "";
        refresh();
    }
    function options() {
        return {
            format: format,
            keepMp3: keepMp3,
            normalize: normalize,
            target: target,
            folder: folder,
            bases: bases,
            roots: musicFolders()
        };
    }
    function refresh() {
        rows = changeSongs ? Mixxx.Normalizer.rows(urls, target) : Mixxx.Normalizer.convertRows(urls, options());
    }
    function toggle(row) {
        const next = Object.assign({}, skipped);
        if (next[row.url])
            delete next[row.url];
        else
            next[row.url] = true;
        skipped = next;
        question = "";
    }
    // The big button. Songs that are changed themselves are asked for once more.
    function start() {
        error = "";
        if (!changeSongs && folder === "")
            pickTarget();
        else if (unmeasured > 0)
            measure();
        else if (changeSongs)
            question = "normalize";
        else
            error = Mixxx.Normalizer.convert(chosen.map(r => r.url), options());
    }
    function answerYes() {
        const undo = question === "undo";
        question = "";
        error = undo ? Mixxx.Normalizer.undo() : Mixxx.Normalizer.apply(chosen.map(r => r.url), target);
    }
    function songs(count) {
        return count + (count === 1 ? " song" : " songs");
    }
    // Name and folder of a row: "hart/tief/a.mp3" -> ["a.mp3", "hart/tief"].
    function partsOf(row) {
        const path = String(!changeSongs && row.to ? row.to : row.file);
        const i = path.lastIndexOf("/");
        return [path.slice(i + 1), i > 0 ? path.slice(0, i) : ""];
    }
    function gigabytes(list) {
        let bytes = 0;
        for (const r of list)
            bytes += r.size;
        return bytes >= 1e9 ? (bytes / 1e9).toFixed(1) + " GB" : Math.max(1, Math.round(bytes / 1e6)) + " MB";
    }
    function signed(value) {
        return (value > 0.05 ? "+" : value < -0.05 ? "−" : "") + Math.abs(value).toFixed(1);
    }
    function lufs(value) {
        return (value < 0 ? "−" : "") + Math.abs(value).toFixed(1);
    }

    DJ.KitWindow {
        id: popup

        locked: root.locked
        title: "Normalize / Convert"

        onClosed: {
            // (Closed while it was measuring.)
            root.measureNext = false;
            if (Mixxx.Normalizer.running === "measuring")
                Mixxx.Normalizer.stop();
        }

        // ---- left: the songs ----
        Rectangle {
            id: songCard

            color: Qt.rgba(1, 1, 1, 0.03)
            radius: 16

            anchors {
                bottom: parent.bottom
                left: parent.left
                right: side.left
                rightMargin: 20
                top: parent.top
                topMargin: popup.top
            }

            // Empty: that is where the songs go.
            Column {
                anchors.centerIn: parent
                spacing: 10
                visible: root.urls.length === 0

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    color: Kit.tint(Kit.accent, dropArea.containsDrag ? 0.3 : 0.14)
                    height: 84
                    radius: 42
                    width: 84

                    DJ.PlayerIcon {
                        anchors.centerIn: parent
                        color: Kit.accent
                        height: 38
                        name: dropArea.containsDrag ? "plus" : "note"
                        width: 38
                    }
                }
                Item {
                    height: 4
                    width: 1
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    color: Kit.text
                    font.pixelSize: 21
                    font.weight: Font.DemiBold
                    text: dropArea.containsDrag ? "Let go to add" : "Drop songs or folders here"
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    color: root.error !== "" ? Kit.warn : Kit.dim
                    font.pixelSize: 14
                    text: root.error !== "" ? root.error : "AIFF, WAV, FLAC, MP3, M4A, OGG"
                }
                Item {
                    height: 6
                    visible: emptySelected.visible
                    width: 1
                }
                DJ.KitPill {
                    id: emptySelected

                    anchors.horizontalCenter: parent.horizontalCenter
                    height: 36
                    icon: "plus"
                    text: "Add the selected " + root.songs(root.player.selectedCount)
                    visible: root.player.selectedCount > 0
                    onClicked: root.addSelected()
                }
            }

            Row {
                id: filterRow

                spacing: 8
                visible: root.urls.length > 0
                x: 16
                y: 16

                Repeater {
                    model: [{ key: "all", text: "All" }, { key: "todo", text: "To do" }, { key: "done", text: root.changeSongs ? "Fits already" : "There already" }, { key: "no", text: "Not possible" }]

                    DJ.KitPill {
                        required property var modelData

                        active: root.filter === modelData.key
                        text: modelData.text + "  " + root.counts[modelData.key]
                        visible: modelData.key === "all" || active || root.counts[modelData.key] > 0
                        onClicked: root.filter = modelData.key
                    }
                }
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 16
                spacing: 8
                visible: root.urls.length > 0
                y: 16

                DJ.KitPill {
                    enabled: !root.locked
                    icon: "plus"
                    text: "Selected " + root.songs(root.player.selectedCount)
                    visible: root.player.selectedCount > 0
                    onClicked: root.addSelected()
                }
                DJ.KitPill {
                    enabled: !root.busy
                    text: "Clear"
                    onClicked: root.clear()
                }
            }
            ListView {
                id: listView

                boundsBehavior: Flickable.StopAtBounds
                clip: true
                model: root.shownRows
                spacing: 2
                visible: root.urls.length > 0

                ScrollBar.vertical: DJ.KitScroll {}

                anchors {
                    bottom: parent.bottom
                    bottomMargin: 10
                    left: parent.left
                    leftMargin: 8
                    right: parent.right
                    rightMargin: 4
                    top: filterRow.bottom
                    topMargin: 12
                }

                delegate: Rectangle {
                    id: rowItem

                    required property var modelData
                    readonly property bool possible: root.canDo(modelData)
                    readonly property bool on: possible && !root.skipped[modelData.url]
                    readonly property bool done: root.groupOf(modelData) === "done"
                    readonly property var parts: root.partsOf(modelData)
                    readonly property real change: modelData.change || 0
                    readonly property bool measured: modelData.drop !== undefined
                    readonly property string about: [parts[1], modelData.note !== "" ? modelData.note : modelData.state === "ok" ? "fits already"
                        : root.normalize && !measured && !root.busy ? (root.changeSongs ? "not measured yet" : "is measured first") : ""].filter(t => t !== "").join("  ·  ")

                    color: rowTap.containsMouse && possible && !root.locked ? Qt.rgba(1, 1, 1, 0.05) : "transparent"
                    height: 52
                    radius: 10
                    width: listView.width - 14

                    DJ.KitCheck {
                        anchors.verticalCenter: parent.verticalCenter
                        done: rowItem.done
                        on: rowItem.on
                        possible: rowItem.possible
                        x: 12
                    }
                    Column {
                        anchors.left: parent.left
                        anchors.leftMargin: 48
                        anchors.right: formatChip.left
                        anchors.rightMargin: 14
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 2

                        Text {
                            color: rowItem.on ? Kit.text : Kit.dim
                            elide: Text.ElideMiddle
                            font.pixelSize: 14
                            text: rowItem.parts[0]
                            width: parent.width
                        }
                        Text {
                            color: Kit.dim
                            elide: Text.ElideRight
                            font.pixelSize: 12
                            text: rowItem.about
                            visible: text !== ""
                            width: parent.width
                        }
                    }
                    Rectangle {
                        id: formatChip

                        readonly property bool changes: rowItem.possible && !root.changeSongs && rowItem.modelData.out !== rowItem.modelData.kind

                        anchors.verticalCenter: parent.verticalCenter
                        color: changes && rowItem.on ? Kit.tint(Kit.accent, 0.16) : Kit.soft
                        height: 24
                        radius: 7
                        width: formatText.implicitWidth + 16
                        x: rowItem.width - 196 - width

                        Text {
                            id: formatText

                            anchors.centerIn: parent
                            color: parent.changes && rowItem.on ? Kit.accent : Kit.dim
                            font.pixelSize: 12
                            text: rowItem.modelData.kind + (parent.changes ? " → " + rowItem.modelData.out : "")
                        }
                    }
                    // How loud the drop is, and how much it goes up or down.
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: Kit.dim
                        font.pixelSize: 13
                        horizontalAlignment: Text.AlignRight
                        text: rowItem.measured ? root.lufs(rowItem.modelData.drop) + " LUFS" : ""
                        width: 90
                        x: rowItem.width - 184
                    }
                    Rectangle {
                        readonly property string tone: rowItem.change < 0 ? Kit.warn : Kit.good

                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        color: rowItem.on ? Kit.tint(tone, 0.15) : Kit.soft
                        height: 24
                        radius: 7
                        visible: rowItem.possible && root.normalize && rowItem.measured && Math.abs(rowItem.change) > 0.05
                        width: 68

                        Text {
                            anchors.centerIn: parent
                            color: rowItem.on ? parent.tone : Kit.dim
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                            text: root.signed(rowItem.change) + " dB"
                        }
                    }
                    MouseArea {
                        id: rowTap

                        anchors.fill: parent
                        enabled: rowItem.possible && !root.locked
                        hoverEnabled: true
                        onClicked: root.toggle(rowItem.modelData)
                    }
                }
            }
            // The dashed frame: always while it is empty, else while songs are held over it.
            DJ.KitDropFrame {
                active: dropArea.containsDrag
                anchors.fill: parent
                visible: root.urls.length === 0 || dropArea.containsDrag
            }
        }

        // ---- right: what happens with them ----
        Item {
            id: side

            width: 340

            anchors {
                bottom: parent.bottom
                right: parent.right
                top: songCard.top
            }

            Column {
                enabled: !root.locked && root.question === ""
                opacity: enabled ? 1 : 0.5
                spacing: 12
                width: parent.width

                DJ.KitCard {
                    DJ.KitTitle {
                        text: "Format"
                    }
                    DJ.KitChoice {
                        options: [{ key: "same", text: "Keep" }, { key: "aif", text: "AIFF" }, { key: "wav", text: "WAV" }, { key: "flac", text: "FLAC" }, { key: "mp3", text: "MP3" }]
                        value: root.format
                        width: parent.width
                        onPicked: key => root.setFormat(key)
                    }
                    DJ.KitSwitchRow {
                        checked: root.keepMp3
                        text: "MP3s stay MP3"
                        visible: root.format !== "same" && root.format !== "mp3"
                        width: parent.width
                        onClicked: root.setKeepMp3(!root.keepMp3)
                    }
                    DJ.KitHint {
                        text: root.format === "same" ? "Every song keeps its format."
                            : root.format === "mp3" ? "320 kbit/s. MP3s are not encoded again."
                            : !root.keepMp3 ? "MP3s are converted too: bigger, not better."
                            : root.normalize ? "MP3s are only normalized." : "MP3s are only copied."
                    }
                }
                DJ.KitCard {
                    DJ.KitSwitchRow {
                        checked: root.normalize
                        strong: true
                        text: "Normalize"
                        width: parent.width
                        onClicked: root.setNormalize(!root.normalize)
                    }
                    Item {
                        height: 40
                        visible: root.normalize
                        width: parent.width

                        DJ.KitRound {
                            enabled: root.target > -16
                            height: 40
                            icon: "minus"
                            onClicked: root.setTarget(root.target - 0.5)
                        }
                        Row {
                            anchors.centerIn: parent
                            spacing: 6

                            Text {
                                id: targetText

                                color: Kit.text
                                font.pixelSize: 24
                                font.weight: Font.DemiBold
                                text: root.lufs(root.target)
                            }
                            Text {
                                anchors.baseline: targetText.baseline
                                color: Kit.dim
                                font.pixelSize: 13
                                text: "LUFS"
                            }
                        }
                        DJ.KitRound {
                            anchors.right: parent.right
                            enabled: root.target < -5
                            height: 40
                            icon: "plus"
                            onClicked: root.setTarget(root.target + 0.5)
                        }
                    }
                    Item {
                        height: 20
                        visible: root.normalize
                        width: parent.width

                        DJ.KitHint {
                            anchors.verticalCenter: parent.verticalCenter
                            horizontalAlignment: Text.AlignHCenter
                            text: "Standard  ·  every drop equally loud"
                            visible: root.target === root.standardTarget
                        }
                        DJ.KitPill {
                            anchors.centerIn: parent
                            height: 24
                            size: 12
                            text: "Back to the standard, " + root.lufs(root.standardTarget)
                            visible: root.target !== root.standardTarget
                            onClicked: root.setTarget(root.standardTarget)
                        }
                    }
                }
                DJ.KitCard {
                    DJ.KitTitle {
                        text: "Save"
                    }
                    DJ.KitChoice {
                        options: [{ key: "new", text: "New files" }, { key: "songs", text: "Overwrite songs", off: root.format !== "same" }]
                        value: root.changeSongs ? "songs" : "new"
                        width: parent.width
                        onPicked: key => root.setInPlace(key === "songs")
                    }
                    // The folder for the new files: a click chooses another one.
                    Rectangle {
                        color: folderTap.containsMouse ? Qt.rgba(1, 1, 1, 0.1) : Kit.soft
                        height: 42
                        radius: 12
                        visible: !root.changeSongs
                        width: parent.width

                        DJ.PlayerIcon {
                            id: folderIcon

                            anchors.verticalCenter: parent.verticalCenter
                            color: root.folder === "" ? Kit.accent : Kit.dim
                            height: 18
                            name: "folder"
                            width: 18
                            x: 12
                        }
                        Text {
                            anchors.left: folderIcon.right
                            anchors.leftMargin: 10
                            anchors.right: openPill.visible ? openPill.left : parent.right
                            anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            color: root.folder === "" ? Kit.accent : Kit.text
                            elide: Text.ElideLeft
                            font.pixelSize: 13
                            text: root.folder === "" ? "Choose a folder" : root.folder
                        }
                        MouseArea {
                            id: folderTap

                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            hoverEnabled: true
                            onClicked: root.pickTarget()
                        }
                        DJ.KitPill {
                            id: openPill

                            anchors.right: parent.right
                            anchors.rightMargin: 7
                            anchors.verticalCenter: parent.verticalCenter
                            height: 28
                            size: 12
                            text: "Open"
                            visible: root.folder !== ""
                            onClicked: Qt.openUrlExternally("file:///" + encodeURI(root.folder).replace(/#/g, "%23").replace(/\?/g, "%3F"))
                        }
                    }
                    DJ.KitHint {
                        text: root.changeSongs ? "The files are replaced, cues and beat grid stay. A copy of the originals is saved first."
                            : root.folder === "" ? "Your songs stay as they are."
                            : root.inLibrary ? "The new files come into the library too." : "Your songs stay as they are."
                    }
                    DJ.KitPill {
                        text: "Undo the last change (" + root.songs(Mixxx.Normalizer.lastRun.count || 0) + ")"
                        visible: root.changeSongs && !root.busy && !!Mixxx.Normalizer.lastRun.count
                        onClicked: {
                            root.error = "";
                            root.question = "undo";
                        }
                    }
                }
            }

            // ---- bottom: what is going on, and the big button ----
            Column {
                anchors.bottom: parent.bottom
                spacing: 12
                width: parent.width

                Text {
                    readonly property bool warns: root.error !== "" || root.question !== "" || Mixxx.Normalizer.problems.length > 0

                    color: warns ? Kit.warn : root.busy ? Kit.text : Mixxx.Normalizer.summary !== "" ? Kit.good : Kit.dim
                    elide: Text.ElideRight
                    font.pixelSize: 13
                    horizontalAlignment: Text.AlignHCenter
                    maximumLineCount: 3
                    text: {
                        const n = Mixxx.Normalizer;
                        if (n.running !== "") {
                            const what = { measuring: "Measuring", writing: "Changing", undoing: "Bringing back", converting: "Working on" }[n.running];
                            return what + " " + Math.min(n.done + 1, n.total) + " of " + n.total + " …";
                        }
                        if (root.error !== "" && root.urls.length > 0)
                            return root.error;
                        if (root.question === "normalize")
                            return "Overwrite " + root.songs(root.chosen.length) + "? The originals (" + root.gigabytes(root.chosen) + ") are saved in Documents/FLXXX3-Backups first.";
                        if (root.question === "undo")
                            return "Bring back " + root.songs(n.lastRun.count) + " as they were on " + n.lastRun.time + "?";
                        if (root.nothingToDo)
                            return root.urls.length > 0 ? "Choose a format or turn Normalize on." : "";
                        return n.summary + (n.problems.length > 0 ? "\n" + n.problems.slice(0, 2).join("\n") : "");
                    }
                    visible: text !== ""
                    width: parent.width
                    wrapMode: Text.WordWrap
                }
                DJ.KitBar {
                    value: Mixxx.Normalizer.total > 0 ? Mixxx.Normalizer.done / Mixxx.Normalizer.total : 0
                    visible: root.busy
                    width: parent.width
                }
                Row {
                    spacing: 10
                    visible: !root.busy && root.question !== ""
                    width: parent.width

                    DJ.KitPill {
                        height: 50
                        size: 15
                        text: "Cancel"
                        width: (parent.width - 10) / 2
                        onClicked: root.question = ""
                    }
                    DJ.KitPill {
                        height: 50
                        main: true
                        size: 15
                        text: root.question === "undo" ? "Bring back" : "Overwrite"
                        width: (parent.width - 10) / 2
                        onClicked: root.answerYes()
                    }
                }
                DJ.KitPill {
                    height: 50
                    size: 15
                    text: "Stop"
                    visible: root.busy
                    width: parent.width
                    onClicked: {
                        root.measureNext = false;
                        Mixxx.Normalizer.stop();
                    }
                }
                DJ.KitPill {
                    readonly property bool needsFolder: !root.changeSongs && root.folder === "" && root.chosen.length > 0

                    enabled: root.chosen.length > 0 || (root.unmeasured > 0 && !root.nothingToDo)
                    height: 50
                    main: true
                    size: 15
                    text: needsFolder ? "Choose a folder"
                        : root.unmeasured > 0 ? "Measure " + root.songs(root.unmeasured)
                        : (root.format === "same" ? "Normalize" : root.normalize ? "Normalize + convert" : "Convert")
                            + (root.chosen.length > 0 ? " " + root.songs(root.chosen.length) : "")
                    visible: !root.busy && root.question === ""
                    width: parent.width
                    onClicked: root.start()
                }
            }
        }

        // Songs and folders from the Explorer. Always a copy for the Explorer: it offers to MOVE
        // files on the same drive, and would then take the originals away.
        DropArea {
            id: dropArea

            anchors.fill: parent
            enabled: root.opened && !root.locked
            z: 10

            onDropped: drop => {
                if (!drop.hasUrls)
                    return;
                drop.accept(Qt.CopyAction);
                root.addPlaces(drop.urls);
            }
            onEntered: drag => {
                if (drag.hasUrls)
                    drag.accept(Qt.CopyAction);
                else
                    drag.accepted = false;
            }
            onPositionChanged: drag => {
                if (drag.hasUrls)
                    drag.accept(Qt.CopyAction);
            }
        }
    }
    Connections {
        // The files are different now: their waveforms are drawn again (the ones of rekordbox stay).
        function onFilesChanged(urls) {
            Mixxx.Analysis.redrawWaveforms(urls);
        }
        function onFilesMade(folder) {
            if (root.inLibrary)
                Mixxx.Library.rescanLibrary();
        }

        target: Mixxx.Normalizer
    }
}
