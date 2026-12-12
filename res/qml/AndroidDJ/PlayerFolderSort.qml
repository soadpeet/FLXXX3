import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// Computer: "Sort into folders" (Utility > Library). The user makes the rules: what a track
// must have (stars, genre, comment, ...) and the folder for it. Below them every file that
// would be moved; nothing happens before "Move". Tracks that are in their folder already are
// only counted. Moving, undo and the rekordbox library: Mixxx.PcSync.
Popup {
    id: dialog

    // The PlayerView (colours, units).
    required property var player
    readonly property real u: player.u * 0.8
    readonly property real f: player.f * 0.82

    // [{ conditions: [{ field, op, value, value2 }], folder }]. Typed texts are written into the
    // objects (a new array would rebuild the rows and take the focus), everything else makes a
    // new array (setRules).
    property var rules: []
    property var from: [] // folders to look in (none: all music folders)
    property var plan: ({ rules: [], moves: [], unmatched: 0 })
    property var off: ({}) // files taken out of the list (path -> true)
    property var last: ({ count: 0, time: "" })
    property string message: ""
    property bool failed: false
    property bool busy: false

    readonly property var fields: [{ id: "rating", t: "Rating" }, { id: "genre", t: "Genre" }, { id: "comment", t: "Comment" },
        { id: "bpm", t: "BPM" }, { id: "key", t: "Key" }, { id: "artist", t: "Artist" }, { id: "title", t: "Title" }, { id: "album", t: "Album" }]
    readonly property var chosen: plan.moves.filter(m => m.problem === "" && !dialog.off[m.from])
    readonly property int thereCount: plan.rules.reduce((n, r) => n + r.there, 0)

    function opsOf(field) {
        if (field === "rating")
            return [{ id: "is", t: "is" }, { id: "min", t: "at least" }, { id: "max", t: "at most" }];
        if (field === "bpm")
            return [{ id: "between", t: "from – to" }];
        return [{ id: "contains", t: "contains" }, { id: "not", t: "does not contain" }, { id: "is", t: "is" }, { id: "empty", t: "is empty" }];
    }
    function nameOf(list, id) {
        const e = list.find(x => x.id === id);
        return e ? e.t : "";
    }
    // "C:/Users/x/Music/Hard Techno/hart" -> "Hard Techno / hart"
    function shortFolder(path) {
        return String(path).split("/").filter(p => p !== "").slice(-2).join(" / ");
    }
    function folderOf(path) {
        return String(path).substring(0, String(path).lastIndexOf("/"));
    }
    function setup() {
        return { from: dialog.from, rules: dialog.rules };
    }
    function refresh() {
        planLater.stop();
        dialog.plan = Mixxx.PcSync.folderPlan(dialog.setup());
        dialog.last = Mixxx.PcSync.lastMove();
    }
    function changed() {
        dialog.message = "";
        Mixxx.PcSync.saveFolderRules(dialog.setup());
        dialog.refresh();
    }
    function setRules(list) {
        dialog.rules = list;
        dialog.changed();
    }
    function addRule() {
        // Like the one before (five rules for the stars are made quickly), without its value.
        const before = dialog.rules.length > 0 ? dialog.rules[dialog.rules.length - 1].conditions[0] : null;
        const field = before ? before.field : "rating";
        dialog.setRules(dialog.rules.concat([{ conditions: [{ field: field, op: before && before.op !== "empty" ? before.op : dialog.opsOf(field)[0].id, value: "", value2: "" }], folder: "" }]));
        Qt.callLater(() => ruleFlick.contentY = Math.max(0, ruleFlick.contentHeight - ruleFlick.height));
    }
    function removeRule(i) {
        dialog.setRules(dialog.rules.filter((r, k) => k !== i));
    }
    function moveRule(i, by) {
        const to = i + by;
        if (to < 0 || to >= dialog.rules.length)
            return;
        const list = dialog.rules.slice();
        list.splice(to, 0, list.splice(i, 1)[0]);
        dialog.setRules(list);
    }
    function setCondition(i, k, values) {
        dialog.setRules(dialog.rules.map((r, n) => n !== i ? r : { folder: r.folder, conditions: r.conditions.map((c, m) => m !== k ? c : Object.assign({}, c, values)) }));
    }
    function setField(i, k, field) {
        dialog.setCondition(i, k, { field: field, op: dialog.opsOf(field)[0].id, value: "", value2: "" });
    }
    function addCondition(i) {
        dialog.setRules(dialog.rules.map((r, n) => n !== i ? r : { folder: r.folder, conditions: r.conditions.concat([{ field: "genre", op: "contains", value: "", value2: "" }]) }));
    }
    function removeCondition(i, k) {
        if (dialog.rules[i].conditions.length < 2)
            dialog.removeRule(i);
        else
            dialog.setRules(dialog.rules.map((r, n) => n !== i ? r : { folder: r.folder, conditions: r.conditions.filter((c, m) => m !== k) }));
    }
    // Typing: no new rows, the numbers follow a moment later.
    function typed(i, k, name, text) {
        dialog.rules[i].conditions[k][name] = text;
        planLater.restart();
    }
    function pickTarget(i) {
        const near = dialog.rules[i].folder || (dialog.rules.slice(0, i).reverse().find(r => r.folder !== "") || { folder: "" }).folder;
        const folder = Mixxx.PcSync.pickFolder("Folder for these tracks", near ? (dialog.rules[i].folder ? near : dialog.folderOf(near)) : dialog.folderOf(dialog.musicFolders()[0] || ""));
        if (folder)
            dialog.setRules(dialog.rules.map((r, n) => n !== i ? r : { folder: folder, conditions: r.conditions }));
    }
    function musicFolders() {
        return Mixxx.Library.libraryDirectories().map(d => String(d && d.path !== undefined ? d.path : d));
    }
    function addFrom(folder) {
        if (folder && dialog.from.indexOf(folder) < 0) {
            dialog.from = dialog.from.concat([folder]);
            dialog.changed();
        }
    }
    function removeFrom(folder) {
        dialog.from = dialog.from.filter(p => p !== folder);
        dialog.changed();
    }
    // A folder of a rule becomes one of the music folders (else its tracks would only show in
    // playlists).
    function addToLibrary(folder) {
        if (Mixxx.Library.addSource((folder.startsWith("/") ? "file://" : "file:///") + folder) === 0)
            Mixxx.Library.rescanLibrary();
        dialog.refresh();
    }
    function toggle(path) {
        const o = Object.assign({}, dialog.off);
        if (o[path])
            delete o[path];
        else
            o[path] = true;
        dialog.off = o;
    }
    function toggleAll() {
        const o = {};
        if (dialog.chosen.length > 0)
            dialog.plan.moves.forEach(m => o[m.from] = true);
        dialog.off = o;
    }
    function run(undo) {
        if (dialog.busy || (!undo && dialog.chosen.length === 0))
            return;
        dialog.busy = true;
        dialog.message = "";
        runLater.undo = undo;
        runLater.start();
    }

    closePolicy: busy ? Popup.NoAutoClose : Popup.CloseOnEscape
    focus: true
    height: parent ? Math.round(parent.height * 0.92) : 600
    modal: true
    padding: Math.round(u * 1.4)
    parent: Overlay.overlay
    width: Math.min(parent ? parent.width - 2 * u : 900, u * 72)
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0

    onAboutToShow: {
        const saved = Mixxx.PcSync.folderRules();
        dialog.from = (Array.isArray(saved.from) ? saved.from : []).map(p => String(p));
        dialog.rules = (saved.rules || []).map(r => ({ folder: String(r.folder || ""),
            conditions: (r.conditions || []).map(c => ({ field: String(c.field), op: String(c.op), value: String(c.value), value2: String(c.value2 || "") })) })).filter(r => r.conditions.length > 0);
        dialog.off = {};
        dialog.message = "";
        dialog.refresh();
    }
    onClosed: if (planLater.running) {
        planLater.stop();
        Mixxx.PcSync.saveFolderRules(dialog.setup());
    }

    Timer {
        id: planLater

        interval: 350
        onTriggered: dialog.changed()
    }
    Timer {
        id: runLater

        property bool undo: false

        interval: 60 // "Moving …" is drawn first
        onTriggered: {
            const result = undo ? Mixxx.PcSync.undoLastMove() : Mixxx.PcSync.moveFiles(dialog.chosen);
            const n = result.moved;
            dialog.failed = result.errors.length > 0;
            dialog.message = (n > 0 || !dialog.failed ? n + (n === 1 ? " file" : " files") + (undo ? " put back. " : " moved. ") : "")
                + result.errors.slice(0, 4).join("\n") + (result.errors.length > 4 ? "\n… and " + (result.errors.length - 4) + " more" : "");
            dialog.off = {};
            dialog.busy = false;
            dialog.refresh();
        }
    }
    // The library was read again (rekordbox changed, stars were given on the phone).
    Connections {
        function onLibraryChanged() {
            if (dialog.opened && !dialog.busy && !planLater.running)
                dialog.refresh();
        }

        target: Mixxx.PcSync
    }

    component Label: Text {
        color: dialog.player.textMain
        font.pixelSize: Math.round(dialog.f * 0.9)
    }
    component Chip: Rectangle {
        id: chip

        property string text: ""
        property bool choice: false // opens a list
        property bool strong: false
        property bool wanted: false // something is still missing here
        signal clicked

        border.color: wanted ? "#c98a2b" : "transparent"
        border.width: wanted ? 1 : 0
        color: strong ? (chipArea.containsMouse ? Qt.lighter(dialog.player.accent, 1.1) : dialog.player.accent) : (chipArea.containsMouse ? "#3c3c48" : "#30303a")
        height: Math.round(dialog.u * 2.1)
        radius: Math.round(dialog.u * 0.45)
        width: chipLabel.width + Math.round(dialog.u * 1.4) + (choice ? chipArrow.width + Math.round(dialog.u * 0.4) : 0)

        Text {
            id: chipLabel

            anchors.left: parent.left
            anchors.leftMargin: Math.round(dialog.u * 0.7)
            anchors.verticalCenter: parent.verticalCenter
            color: chip.strong ? "#111111" : dialog.player.textMain
            elide: Text.ElideMiddle
            font.pixelSize: Math.round(dialog.f * 0.88)
            font.weight: chip.strong ? Font.DemiBold : Font.Normal
            text: chip.text
            width: Math.min(implicitWidth, Math.round(dialog.u * 20))
        }
        DJ.PlayerIcon {
            id: chipArrow

            anchors.right: parent.right
            anchors.rightMargin: Math.round(dialog.u * 0.6)
            anchors.verticalCenter: parent.verticalCenter
            color: dialog.player.textDim
            height: Math.round(dialog.u * 0.8)
            name: "down"
            visible: chip.choice
            width: height
        }
        MouseArea {
            id: chipArea

            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            enabled: !dialog.busy
            hoverEnabled: true
            onClicked: chip.clicked()
        }
    }
    component SmallIcon: Item {
        id: small

        property alias name: smallIcon.name
        property alias turned: smallIcon.rotation
        property bool active: true
        signal clicked

        height: Math.round(dialog.u * 2.1)
        opacity: active ? 1 : 0.25
        width: Math.round(dialog.u * 1.6)

        DJ.PlayerIcon {
            id: smallIcon

            anchors.centerIn: parent
            color: smallArea.containsMouse && small.active ? dialog.player.textMain : dialog.player.textDim
            height: Math.round(dialog.u * 0.95)
            width: height
        }
        MouseArea {
            id: smallArea

            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            enabled: small.active && !dialog.busy
            hoverEnabled: true
            onClicked: small.clicked()
        }
    }
    component ValueField: TextField {
        id: field

        property bool wanted: text.trim() === ""

        bottomPadding: 0
        color: dialog.player.textMain
        enabled: !dialog.busy
        font.pixelSize: Math.round(dialog.f * 0.88)
        height: Math.round(dialog.u * 2.1)
        placeholderTextColor: "#6e6e78"
        selectByMouse: true
        selectedTextColor: "#111111"
        selectionColor: dialog.player.accent
        topPadding: 0
        verticalAlignment: TextInput.AlignVCenter

        background: Rectangle {
            border.color: field.activeFocus ? dialog.player.accent : (field.wanted ? "#c98a2b" : "#3a3a44")
            border.width: 1
            color: "#16161b"
            radius: Math.round(dialog.u * 0.45)
        }
    }
    // Five stars; a click on the chosen one: no stars.
    component Stars: Row {
        id: stars

        property int value: -1 // -1: nothing chosen yet
        property bool editable: false
        signal picked(int value)

        Repeater {
            model: 5

            Text {
                id: star

                required property int index

                color: index < stars.value ? "#f5c542" : (stars.editable && stars.value < 0 ? "#c98a2b" : "#4a4a55")
                font.pixelSize: Math.round(dialog.f * (stars.editable ? 1.25 : 0.85))
                rightPadding: Math.round(dialog.u * 0.1)
                text: "★"

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    enabled: stars.editable && !dialog.busy
                    onClicked: stars.picked(stars.value === star.index + 1 ? 0 : star.index + 1)
                }
            }
        }
    }

    background: Rectangle {
        color: "#22222a"
        radius: Math.round(dialog.u * 0.9)

        MouseArea {
            acceptedButtons: Qt.AllButtons
            anchors.fill: parent
            onPressed: dialog.contentItem.forceActiveFocus() // ends typing
        }
    }
    Overlay.modal: Rectangle {
        color: "#b0000000"
    }

    // A list to choose from, at the chip it belongs to.
    Popup {
        id: choiceMenu

        property var entries: []
        property var done: null

        function show(item, entries, done) {
            choiceMenu.entries = entries;
            choiceMenu.done = done;
            const p = item.mapToItem(dialog.contentItem, 0, item.height + 2);
            choiceMenu.x = Math.min(p.x, dialog.contentItem.width - choiceMenu.width);
            choiceMenu.y = p.y;
            choiceMenu.open();
        }

        focus: true
        margins: Math.round(dialog.u * 0.5)
        modal: true
        padding: Math.round(dialog.u * 0.4)
        width: Math.round(dialog.u * 22)

        background: Rectangle {
            border.color: "#44444f"
            border.width: 1
            color: "#2b2b34"
            radius: Math.round(dialog.u * 0.5)
        }
        Overlay.modal: Item {}

        contentItem: Column {
            Repeater {
                model: choiceMenu.entries

                Rectangle {
                    id: entry

                    required property var modelData

                    color: entryArea.containsMouse ? "#3c3c48" : "transparent"
                    height: Math.round(dialog.u * 2.1)
                    radius: Math.round(dialog.u * 0.35)
                    width: choiceMenu.availableWidth

                    Label {
                        anchors.left: parent.left
                        anchors.leftMargin: Math.round(dialog.u * 0.8)
                        anchors.verticalCenter: parent.verticalCenter
                        elide: Text.ElideMiddle
                        text: entry.modelData.t
                        width: parent.width - Math.round(dialog.u * 1.6)
                    }
                    MouseArea {
                        id: entryArea

                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: {
                            const done = choiceMenu.done;
                            choiceMenu.close();
                            done(entry.modelData.id);
                        }
                    }
                }
            }
        }
    }

    contentItem: Item {
        // ---- head ----
        Item {
            id: head

            height: Math.round(dialog.u * 2.4)
            width: parent.width

            Label {
                anchors.verticalCenter: parent.verticalCenter
                font.pixelSize: Math.round(dialog.f * 1.3)
                font.weight: Font.DemiBold
                text: "Sort into folders"
            }
            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                SmallIcon {
                    name: "close"
                    onClicked: dialog.close()
                }
            }
        }
        // ---- where to look ----
        Flow {
            id: fromFlow

            anchors.top: head.bottom
            anchors.topMargin: Math.round(dialog.u * 0.4)
            spacing: Math.round(dialog.u * 0.5)
            width: parent.width

            Label {
                color: dialog.player.textDim
                height: Math.round(dialog.u * 2.1)
                text: dialog.from.length === 0 ? "Look for tracks in all music folders" : "Look for tracks in"
                verticalAlignment: Text.AlignVCenter
            }
            Repeater {
                model: dialog.from

                Rectangle {
                    id: fromItem

                    required property string modelData

                    color: "#30303a"
                    height: Math.round(dialog.u * 2.1)
                    radius: Math.round(dialog.u * 0.45)
                    width: fromRow.width + Math.round(dialog.u * 0.9)

                    Row {
                        id: fromRow

                        spacing: Math.round(dialog.u * 0.2)
                        x: Math.round(dialog.u * 0.7)

                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            font.pixelSize: Math.round(dialog.f * 0.88)
                            text: dialog.shortFolder(fromItem.modelData)
                        }
                        SmallIcon {
                            name: "close"
                            onClicked: dialog.removeFrom(fromItem.modelData)
                        }
                    }
                }
            }
            Chip {
                id: fromChip

                text: dialog.from.length === 0 ? "Only in certain folders …" : "+ Add folder"
                onClicked: choiceMenu.show(fromChip, dialog.musicFolders().filter(p => dialog.from.indexOf(p) < 0).map(p => ({ id: p, t: dialog.shortFolder(p) })).concat([{ id: "?", t: "Another folder …" }]), id => {
                    dialog.addFrom(id === "?" ? Mixxx.PcSync.pickFolder("Look for tracks in", dialog.from[dialog.from.length - 1] || dialog.musicFolders()[0] || "") : id);
                })
            }
        }

        // ---- rules ----
        Flickable {
            id: ruleFlick

            anchors.top: fromFlow.bottom
            anchors.topMargin: Math.round(dialog.u * 0.8)
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            contentHeight: ruleColumn.height
            height: Math.min(contentHeight, Math.round((parent.height - head.height - fromFlow.height - foot.height) * 0.52))
            width: parent.width

            ScrollBar.vertical: ScrollBar {}

            Column {
                id: ruleColumn

                spacing: Math.round(dialog.u * 0.5)
                width: parent.width - Math.round(dialog.u * 1.0)

                Label {
                    color: dialog.player.textDim
                    text: dialog.rules.length === 0 ? "Make a rule: what a track must have, and the folder it belongs in."
                                                    : "From top to bottom, the first rule that fits counts."
                }
                Repeater {
                    model: dialog.rules

                    Rectangle {
                        id: rule

                        required property int index
                        required property var modelData
                        readonly property var info: dialog.plan.rules[index] || { toMove: 0, there: 0, problem: "" }

                        color: "#1a1a20"
                        height: ruleFlow.height + Math.round(dialog.u * 1.0)
                        radius: Math.round(dialog.u * 0.6)
                        width: ruleColumn.width

                        Row {
                            id: ruleOrder

                            anchors.left: parent.left
                            anchors.leftMargin: Math.round(dialog.u * 0.4)
                            anchors.top: parent.top
                            anchors.topMargin: Math.round(dialog.u * 0.5)

                            SmallIcon {
                                active: rule.index > 0
                                name: "down"
                                turned: 180
                                onClicked: dialog.moveRule(rule.index, -1)
                            }
                            SmallIcon {
                                active: rule.index < dialog.rules.length - 1
                                name: "down"
                                onClicked: dialog.moveRule(rule.index, 1)
                            }
                        }
                        Flow {
                            id: ruleFlow

                            anchors.left: ruleOrder.right
                            anchors.leftMargin: Math.round(dialog.u * 0.6)
                            anchors.right: ruleInfo.left
                            anchors.rightMargin: Math.round(dialog.u * 0.8)
                            anchors.top: ruleOrder.top
                            spacing: Math.round(dialog.u * 0.5)

                            Repeater {
                                model: rule.modelData.conditions

                                Row {
                                    id: cond

                                    required property int index
                                    required property var modelData

                                    spacing: Math.round(dialog.u * 0.4)

                                    Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        color: dialog.player.textDim
                                        text: "and"
                                        visible: cond.index > 0
                                    }
                                    Chip {
                                        id: fieldChip

                                        choice: true
                                        text: dialog.nameOf(dialog.fields, cond.modelData.field)
                                        onClicked: choiceMenu.show(fieldChip, dialog.fields, id => dialog.setField(rule.index, cond.index, id))
                                    }
                                    Chip {
                                        id: opChip

                                        choice: true
                                        text: dialog.nameOf(dialog.opsOf(cond.modelData.field), cond.modelData.op)
                                        visible: cond.modelData.field !== "bpm"
                                        onClicked: choiceMenu.show(opChip, dialog.opsOf(cond.modelData.field), id => dialog.setCondition(rule.index, cond.index, { op: id }))
                                    }
                                    Stars {
                                        anchors.verticalCenter: parent.verticalCenter
                                        editable: true
                                        value: cond.modelData.value === "" ? -1 : Number(cond.modelData.value)
                                        visible: cond.modelData.field === "rating"
                                        onPicked: value => dialog.setCondition(rule.index, cond.index, { value: String(value) })
                                    }
                                    Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        color: dialog.player.textDim
                                        text: "no stars"
                                        visible: cond.modelData.field === "rating" && cond.modelData.value === "0"
                                    }
                                    ValueField {
                                        placeholderText: cond.modelData.field === "bpm" ? "from" : "text"
                                        text: cond.modelData.value
                                        visible: cond.modelData.field !== "rating" && cond.modelData.op !== "empty"
                                        width: Math.round(dialog.u * (cond.modelData.field === "bpm" ? 5 : 11))
                                        onTextEdited: dialog.typed(rule.index, cond.index, "value", text)
                                    }
                                    Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        color: dialog.player.textDim
                                        text: "–"
                                        visible: cond.modelData.field === "bpm"
                                    }
                                    ValueField {
                                        placeholderText: "to"
                                        text: cond.modelData.value2
                                        visible: cond.modelData.field === "bpm"
                                        width: Math.round(dialog.u * 5)
                                        onTextEdited: dialog.typed(rule.index, cond.index, "value2", text)
                                    }
                                    SmallIcon {
                                        name: "close"
                                        visible: rule.modelData.conditions.length > 1
                                        onClicked: dialog.removeCondition(rule.index, cond.index)
                                    }
                                }
                            }
                            Chip {
                                text: "+ and"
                                onClicked: dialog.addCondition(rule.index)
                            }
                            Label {
                                height: Math.round(dialog.u * 2.1)
                                text: "→"
                                verticalAlignment: Text.AlignVCenter
                            }
                            Chip {
                                text: rule.modelData.folder === "" ? "Choose folder …" : dialog.shortFolder(rule.modelData.folder)
                                wanted: rule.modelData.folder === ""
                                onClicked: dialog.pickTarget(rule.index)
                            }
                            Chip {
                                text: "+ Add to the music folders"
                                visible: !!rule.info.outside
                                wanted: true
                                onClicked: dialog.addToLibrary(rule.modelData.folder)
                            }
                        }
                        Column {
                            id: ruleInfo

                            anchors.right: ruleClose.left
                            anchors.rightMargin: Math.round(dialog.u * 0.4)
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.round(dialog.u * 13)

                            Label {
                                color: rule.info.problem !== "" ? "#e0a040" : (rule.info.toMove > 0 ? dialog.player.textMain : dialog.player.textDim)
                                horizontalAlignment: Text.AlignRight
                                text: rule.info.problem !== "" ? rule.info.problem : rule.info.toMove + " to move"
                                width: parent.width
                            }
                            Label {
                                color: dialog.player.textDim
                                font.pixelSize: Math.round(dialog.f * 0.8)
                                horizontalAlignment: Text.AlignRight
                                text: rule.info.there + " already there"
                                visible: rule.info.problem === ""
                                width: parent.width
                            }
                        }
                        SmallIcon {
                            id: ruleClose

                            anchors.right: parent.right
                            anchors.rightMargin: Math.round(dialog.u * 0.3)
                            anchors.verticalCenter: parent.verticalCenter
                            name: "close"
                            onClicked: dialog.removeRule(rule.index)
                        }
                    }
                }
                Chip {
                    text: "+ Add rule"
                    onClicked: dialog.addRule()
                }
            }
        }

        // ---- what would be moved ----
        Item {
            id: listHead

            anchors.top: ruleFlick.bottom
            anchors.topMargin: Math.round(dialog.u * 0.9)
            height: Math.round(dialog.u * 2.2)
            visible: dialog.rules.length > 0
            width: parent.width

            Label {
                anchors.left: parent.left
                anchors.right: allChip.left
                anchors.verticalCenter: parent.verticalCenter
                elide: Text.ElideRight
                text: dialog.chosen.length + " to move,  " + dialog.thereCount + " already in the right folder"
                    + (dialog.plan.unmatched > 0 ? ",  " + dialog.plan.unmatched + " without a rule (stay)" : "")
            }
            Chip {
                id: allChip

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: dialog.chosen.length > 0 ? "Tick none" : "Tick all"
                visible: dialog.plan.moves.length > 0
                onClicked: dialog.toggleAll()
            }
        }
        Rectangle {
            anchors.bottom: foot.top
            anchors.bottomMargin: Math.round(dialog.u * 0.8)
            anchors.top: listHead.bottom
            anchors.topMargin: Math.round(dialog.u * 0.3)
            color: "#16161b"
            radius: Math.round(dialog.u * 0.5)
            visible: dialog.rules.length > 0
            width: parent.width

            Label {
                anchors.centerIn: parent
                color: dialog.player.textDim
                text: dialog.thereCount > 0 ? "Nothing to move." : "No track fits."
                visible: dialog.plan.moves.length === 0
            }
            ListView {
                id: moveList

                anchors.fill: parent
                anchors.margins: Math.round(dialog.u * 0.4)
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                model: dialog.plan.moves

                ScrollBar.vertical: ScrollBar {}

                delegate: Rectangle {
                    id: move

                    required property var modelData
                    readonly property bool possible: modelData.problem === ""
                    readonly property bool ticked: possible && !dialog.off[modelData.from]

                    color: moveArea.containsMouse && possible ? "#24242c" : "transparent"
                    height: Math.round(dialog.u * 2.1)
                    radius: Math.round(dialog.u * 0.3)
                    width: ListView.view ? ListView.view.width - Math.round(dialog.u * 0.9) : 0

                    Rectangle {
                        id: box

                        anchors.left: parent.left
                        anchors.leftMargin: Math.round(dialog.u * 0.5)
                        anchors.verticalCenter: parent.verticalCenter
                        border.color: move.ticked ? dialog.player.accent : "#5a5a66"
                        border.width: 1
                        color: move.ticked ? dialog.player.accent : "transparent"
                        height: Math.round(dialog.u * 1.1)
                        opacity: move.possible ? 1 : 0.3
                        radius: Math.round(dialog.u * 0.25)
                        width: height

                        DJ.PlayerIcon {
                            anchors.centerIn: parent
                            color: "#111111"
                            height: Math.round(parent.height * 0.8)
                            name: "check"
                            visible: move.ticked
                            width: height
                        }
                    }
                    Label {
                        id: moveTitle

                        anchors.left: box.right
                        anchors.leftMargin: Math.round(dialog.u * 0.8)
                        anchors.verticalCenter: parent.verticalCenter
                        color: move.ticked ? dialog.player.textMain : dialog.player.textDim
                        elide: Text.ElideRight
                        text: (move.modelData.artist ? move.modelData.artist + " – " : "") + move.modelData.title
                        width: Math.round(parent.width * 0.38)
                    }
                    Stars {
                        id: moveStars

                        anchors.left: moveTitle.right
                        anchors.leftMargin: Math.round(dialog.u * 0.8)
                        anchors.verticalCenter: parent.verticalCenter
                        value: move.modelData.rating
                    }
                    Label {
                        id: moveFrom

                        anchors.left: moveStars.right
                        anchors.leftMargin: Math.round(dialog.u * 1.2)
                        anchors.verticalCenter: parent.verticalCenter
                        color: dialog.player.textDim
                        elide: Text.ElideRight
                        text: dialog.shortFolder(dialog.folderOf(move.modelData.from))
                        width: Math.round((parent.width - x) * 0.46)
                    }
                    Label {
                        anchors.left: moveFrom.right
                        anchors.leftMargin: Math.round(dialog.u * 0.6)
                        anchors.right: parent.right
                        anchors.rightMargin: Math.round(dialog.u * 0.5)
                        anchors.verticalCenter: parent.verticalCenter
                        color: !move.possible ? "#e0a040" : (move.ticked ? dialog.player.textMain : dialog.player.textDim)
                        elide: Text.ElideRight
                        text: "→  " + (move.possible ? dialog.shortFolder(dialog.folderOf(move.modelData.to)) : "stays: " + move.modelData.problem)
                    }
                    MouseArea {
                        id: moveArea

                        anchors.fill: parent
                        enabled: move.possible && !dialog.busy
                        hoverEnabled: true
                        onClicked: dialog.toggle(move.modelData.from)
                    }
                }
            }
        }

        // ---- foot ----
        Item {
            id: foot

            anchors.bottom: parent.bottom
            height: Math.max(Math.round(dialog.u * 2.6), footText.height)
            width: parent.width

            Label {
                id: footText

                anchors.left: parent.left
                anchors.right: footButtons.left
                anchors.rightMargin: Math.round(dialog.u * 1.0)
                anchors.verticalCenter: parent.verticalCenter
                color: dialog.failed && dialog.message !== "" ? "#e0a040" : dialog.player.textDim
                text: dialog.busy ? "Moving …" : (dialog.message !== "" ? dialog.message : "rekordbox must be closed. Playlists, cues and stars stay; a backup is made first.")
                wrapMode: Text.Wrap
            }
            Row {
                id: footButtons

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: Math.round(dialog.u * 0.6)

                Chip {
                    text: "Undo last move (" + dialog.last.count + ")"
                    visible: dialog.last.count > 0
                    onClicked: dialog.run(true)
                }
                Chip {
                    opacity: dialog.chosen.length > 0 && !dialog.busy ? 1 : 0.4
                    strong: true
                    text: "Move " + dialog.chosen.length + (dialog.chosen.length === 1 ? " file" : " files")
                    onClicked: dialog.run(false)
                }
            }
        }
    }
}
