import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls 2.12

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PREPARATION: the keys of the keyboard. All of them in one list, with the overview (F1) where
// each one can be given another key. The deck itself does what a key means (PrepDeck.runKey()),
// the list and the tags are done by PlayerView (runKey()).
Item {
    id: root

    required property var player
    required property var deck
    readonly property bool opened: popup.opened
    function open() {
        root.waiting = "";
        root.note = "";
        popup.open();
    }

    // deck: needs a loaded song; repeat: goes on while the key is held.
    readonly property var actions: {
        const list = [
            { id: "play", def: "Space", deck: true },
            { id: "cue", def: "C", deck: true },
            { id: "back", def: "Left", deck: true, repeat: true },
            { id: "forward", def: "Right", deck: true, repeat: true },
            { id: "quantize", def: "Q", deck: true },
            { id: "hotnext", def: "H", deck: true },
            { id: "memory", def: "M", deck: true },
            { id: "loop", def: "L", deck: true },
            { id: "loophalf", def: "-", also: "Num+-", deck: true, repeat: true },
            { id: "loopdouble", def: "+", also: "Num++", deck: true, repeat: true },
            { id: "listup", def: "Up", repeat: true, pc: true },
            { id: "listdown", def: "Down", repeat: true, pc: true },
            { id: "load", def: "Return", also: "Enter", pc: true },
            { id: "search", def: "Ctrl+F", pc: true },
            { id: "tags", def: "Ctrl+E", pc: true },
            { id: "undotag", def: "Ctrl+Z", pc: true },
            { id: "help", def: "F1", pc: true }
        ];
        for (let i = 1; i <= 8; ++i) {
            list.push({ id: "hot" + i, def: String(i), also: "Num+" + i, deck: true });
            list.push({ id: "clear" + i, def: "Shift+" + i, deck: true, pc: true });
        }
        for (let i = 0; i <= 5; ++i)
            list.push({ id: "star" + i, def: "Ctrl+" + i, pc: true });
        return list;
    }
    readonly property var groups: [
        { t: "PLAY", rows: [
            { t: "Play / pause", ids: ["play"] }, { t: "CUE", ids: ["cue"] },
            { t: "Jump back / forward", ids: ["back", "forward"] }, { t: "Quantize", ids: ["quantize"] }] },
        { t: "CUES", rows: [
            { t: "Set the next free hot cue", ids: ["hotnext"] }, { t: "Set a memory cue", ids: ["memory"] },
            { t: "Hot cue 1 – 8 (set or play)", ids: [1, 2, 3, 4, 5, 6, 7, 8].map(i => "hot" + i) },
            { t: "Delete hot cue 1 – 8", ids: [1, 2, 3, 4, 5, 6, 7, 8].map(i => "clear" + i) }] },
        { t: "LOOP", rows: [
            { t: "Loop on / off", ids: ["loop"] }, { t: "Half / double length", ids: ["loophalf", "loopdouble"] }] },
        { t: "LIST", rows: [
            { t: "Song above / below", ids: ["listup", "listdown"] }, { t: "Load the song", ids: ["load"] },
            { t: "Search", ids: ["search"] }] },
        { t: "STARS AND TAGS", rows: [
            { t: "0 – 5 stars for the loaded song", ids: [0, 1, 2, 3, 4, 5].map(i => "star" + i) },
            { t: "Edit Tags", ids: ["tags"] }, { t: "Take the last tag edit back", ids: ["undotag"] }] },
        { t: "HELP", rows: [{ t: "This overview", ids: ["help"] }] }
    ]
    // Not to be given away (id "": they are not in the list above).
    readonly property var reserved: ["Esc", "Delete", "Tab", "Shift+Tab", "Backspace", "Ctrl+A", "F11"]

    // The keys the user chose: id -> key ("" = none). Only what differs from the standard.
    property var chosen: {
        try {
            const v = JSON.parse(String(Mixxx.Config.androidSetting("prep_keys", "")) || "{}");
            return v && typeof v === "object" ? v : {};
        } catch (e) {
            return {};
        }
    }
    function store(map) {
        root.chosen = map;
        Mixxx.Config.setAndroidSetting("prep_keys", JSON.stringify(map));
    }
    function actionOf(id) {
        return root.actions.find(a => a.id === id);
    }
    function keyOf(id) {
        return root.chosen[id] !== undefined ? String(root.chosen[id]) : root.actionOf(id).def;
    }
    function sequencesOf(action) {
        if (root.chosen[action.id] !== undefined)
            return root.chosen[action.id] === "" ? [] : [String(root.chosen[action.id])];
        // The key next to it (number block) only while no other action has it.
        const also = action.also && !Object.keys(root.chosen).some(k => root.chosen[k] === action.also) ? [action.also] : [];
        return [action.def].concat(also);
    }
    function assign(id, key) {
        root.note = "";
        if (root.reserved.indexOf(key) >= 0) {
            root.note = root.shown(key) + " always keeps its meaning. Choose another key.";
            return;
        }
        const map = Object.assign({}, root.chosen);
        const other = root.actions.find(a => a.id !== id && root.keyOf(a.id) === key);
        if (other) {
            map[other.id] = "";
            root.note = root.shown(key) + " was \"" + root.nameOf(other.id) + "\", which has no key now.";
        }
        map[id] = key;
        if (map[id] === root.actionOf(id).def)
            delete map[id];
        root.waiting = "";
        root.store(map);
    }
    function nameOf(id) {
        for (const g of root.groups) {
            const row = g.rows.find(r => r.ids.indexOf(id) >= 0);
            if (row)
                return row.ids.length > 2 ? row.t + ": " + id.slice(-1) : row.t;
        }
        return id;
    }
    // As written on the keyboard.
    function shown(key) {
        if (key === "")
            return "–";
        const names = { Left: "←", Right: "→", Up: "↑", Down: "↓", Return: "Enter" };
        const parts = key.length > 1 && key.endsWith("+") ? [key.slice(0, -1).replace(/\+$/, ""), "+"].filter(p => p !== "") : key.split("+");
        return key.length === 1 ? key : parts.map(p => names[p] || p).join(" ");
    }
    // The name of a pressed key as a shortcut knows it ("" for Shift, Ctrl ... alone).
    function keyFrom(event) {
        const named = {};
        named[Qt.Key_Space] = "Space";
        named[Qt.Key_Return] = "Return";
        named[Qt.Key_Enter] = "Enter";
        named[Qt.Key_Left] = "Left";
        named[Qt.Key_Right] = "Right";
        named[Qt.Key_Up] = "Up";
        named[Qt.Key_Down] = "Down";
        named[Qt.Key_Home] = "Home";
        named[Qt.Key_End] = "End";
        named[Qt.Key_PageUp] = "PgUp";
        named[Qt.Key_PageDown] = "PgDown";
        named[Qt.Key_Insert] = "Ins";
        named[Qt.Key_Delete] = "Delete";
        named[Qt.Key_Backspace] = "Backspace";
        named[Qt.Key_Tab] = "Tab";
        named[Qt.Key_Backtab] = "Tab";
        const ctrl = event.modifiers & Qt.ControlModifier ? "Ctrl+" : "";
        const alt = event.modifiers & Qt.AltModifier ? "Alt+" : "";
        const shift = event.modifiers & Qt.ShiftModifier ? "Shift+" : "";
        if (event.key >= Qt.Key_F1 && event.key <= Qt.Key_F12)
            return ctrl + alt + shift + "F" + (event.key - Qt.Key_F1 + 1);
        if (named[event.key] !== undefined)
            return ctrl + alt + shift + named[event.key];
        const pad = event.modifiers & Qt.KeypadModifier ? "Num+" : "";
        // The row of digits with Shift gives other characters: the digit counts.
        if (shift !== "" && pad === "" && Qt.platform.os === "windows" && event.nativeScanCode >= 2 && event.nativeScanCode <= 11)
            return ctrl + alt + "Shift+" + (event.nativeScanCode - 1) % 10;
        if (event.key >= Qt.Key_A && event.key <= Qt.Key_Z || event.key >= Qt.Key_0 && event.key <= Qt.Key_9)
            return ctrl + alt + shift + pad + String.fromCharCode(event.key);
        // Other characters as they are typed ("+", "Ö"): with the Shift they need.
        if (event.text.length === 1 && event.text.charCodeAt(0) > 32 && ctrl === "" && alt === "")
            return pad + event.text.toUpperCase();
        return "";
    }

    // ---- the shortcuts ----
    Repeater {
        model: root.actions

        Item {
            id: keyItem

            required property var modelData

            Shortcut {
                autoRepeat: !!keyItem.modelData.repeat
                enabled: !root.player.tagEditing && (!keyItem.modelData.pc || root.player.desktop)
                    && (keyItem.modelData.deck ? root.deck.visible && root.deck.keysFree && root.deck.loaded
                                               : root.player.visible && root.player.prep && root.player.desktop && !root.player.popupOpen && !root.player.libraryBlocked)
                    && (keyItem.modelData.id !== "undotag" || root.player.tagShown)
                sequences: root.sequencesOf(keyItem.modelData)
                onActivated: keyItem.modelData.deck ? root.deck.runKey(keyItem.modelData.id) : root.player.runKey(keyItem.modelData.id)
            }
        }
    }

    // ---- the overview ----
    // The action that waits for its new key.
    property string waiting: ""
    property string note: ""

    Popup {
        id: popup

        readonly property real u: root.player.u
        readonly property real f: root.player.f

        closePolicy: Popup.CloseOnEscape
        focus: true
        height: parent ? Math.min(parent.height - 2 * u, contentItem.implicitHeight + 2 * padding) : 600
        modal: true
        padding: Math.round(u * 1.3)
        parent: Overlay.overlay
        width: parent ? Math.min(parent.width - 2 * u, Math.round(u * 62)) : 900
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0

        onClosed: root.waiting = ""

        background: Rectangle {
            color: "#22222a"
            radius: Math.round(popup.u * 0.9)

            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
                onClicked: root.waiting = ""
            }
        }
        Overlay.modal: Rectangle {
            color: "#b0000000"
        }

        contentItem: FocusScope {
            id: catcher

            focus: true
            implicitHeight: head.height + body.implicitHeight + foot.height + 2 * Math.round(popup.u)

            // While a key is chosen no shortcut takes it away.
            Keys.onShortcutOverride: event => event.accepted = root.waiting !== ""
            Keys.onPressed: event => {
                if (root.waiting === "")
                    return;
                event.accepted = true;
                if (event.key === Qt.Key_Escape) {
                    root.waiting = "";
                    return;
                }
                const key = root.keyFrom(event);
                if (key !== "")
                    root.assign(root.waiting, key);
            }

            Item {
                id: head

                height: Math.round(popup.u * 2.4)
                width: parent.width

                Text {
                    id: headTitle

                    anchors.verticalCenter: parent.verticalCenter
                    color: root.player.textMain
                    font.pixelSize: Math.round(popup.f * 1.1)
                    font.weight: Font.DemiBold
                    text: "Shortcuts"
                }
                Text {
                    anchors.left: headTitle.right
                    anchors.leftMargin: popup.u
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    color: root.waiting !== "" || root.note !== "" ? root.player.accent : root.player.textDim
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(popup.f * 0.75)
                    text: root.waiting !== "" ? (root.note !== "" ? root.note : "Press the new key for \"" + root.nameOf(root.waiting) + "\"  ·  Esc: leave it")
                        : root.note !== "" ? root.note : "PREPARATION  ·  click a key to change it"
                }
            }
            Flickable {
                id: flick

                anchors.bottom: foot.top
                anchors.bottomMargin: Math.round(popup.u * 0.8)
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: head.bottom
                anchors.topMargin: Math.round(popup.u * 0.2)
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                contentHeight: body.implicitHeight

                Row {
                    id: body

                    readonly property real half: Math.round((flick.width - spacing) / 2)

                    spacing: Math.round(popup.u * 2)

                    Repeater {
                        model: [root.groups.slice(0, 2), root.groups.slice(2)]

                        Column {
                            id: side

                            required property var modelData

                            spacing: Math.round(popup.u * 0.9)
                            width: body.half

                            Repeater {
                                model: side.modelData

                                Column {
                                    id: groupBox

                                    required property var modelData

                                    spacing: Math.round(popup.u * 0.35)
                                    width: side.width

                                    Text {
                                        color: "#6e6e78"
                                        font.letterSpacing: 1
                                        font.pixelSize: Math.round(popup.f * 0.62)
                                        text: groupBox.modelData.t
                                    }
                                    Repeater {
                                        model: groupBox.modelData.rows

                                        Item {
                                            id: line

                                            required property var modelData
                                            // Many keys: below the name.
                                            readonly property bool many: modelData.ids.length > 2

                                            height: many ? lineName.implicitHeight + chips.height + Math.round(popup.u * 0.3) : chips.height
                                            width: groupBox.width

                                            Text {
                                                id: lineName

                                                color: root.player.textMain
                                                elide: Text.ElideRight
                                                font.pixelSize: Math.round(popup.f * 0.78)
                                                text: line.modelData.t
                                                width: line.many ? parent.width : parent.width - chips.width - popup.u
                                                y: line.many ? 0 : Math.round((chips.height - height) / 2)
                                            }
                                            Row {
                                                id: chips

                                                anchors.bottom: parent.bottom
                                                anchors.left: line.many ? parent.left : undefined
                                                anchors.right: line.many ? undefined : parent.right
                                                height: Math.round(popup.u * 1.7)
                                                spacing: Math.round(popup.u * 0.3)

                                                Repeater {
                                                    model: line.modelData.ids

                                                    Rectangle {
                                                        id: chip

                                                        required property string modelData
                                                        readonly property bool waits: root.waiting === modelData
                                                        readonly property bool own: root.chosen[modelData] !== undefined

                                                        border.color: waits || own ? root.player.accent : Qt.rgba(1, 1, 1, 0.16)
                                                        border.width: 1
                                                        color: waits ? Qt.rgba(1, 0.48, 0.1, 0.25) : chipArea.containsMouse ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(1, 1, 1, 0.06)
                                                        height: chips.height
                                                        radius: Math.round(popup.u * 0.3)
                                                        width: Math.max(Math.round(popup.u * 1.9), chipText.implicitWidth + Math.round(popup.u * (line.many ? 0.7 : 1.1)))

                                                        Text {
                                                            id: chipText

                                                            anchors.centerIn: parent
                                                            color: root.player.textMain
                                                            font.pixelSize: Math.round(popup.f * (line.many ? 0.62 : 0.72))
                                                            text: chip.waits ? "…" : root.shown(root.keyOf(chip.modelData))
                                                        }
                                                        MouseArea {
                                                            id: chipArea

                                                            anchors.fill: parent
                                                            cursorShape: Qt.PointingHandCursor
                                                            hoverEnabled: true
                                                            onClicked: {
                                                                root.note = "";
                                                                root.waiting = chip.waits ? "" : chip.modelData;
                                                                catcher.forceActiveFocus();
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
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
                height: Math.round(popup.u * 2.4)
                width: parent.width

                Text {
                    anchors.left: parent.left
                    anchors.right: buttons.left
                    anchors.rightMargin: popup.u
                    anchors.verticalCenter: parent.verticalCenter
                    color: root.player.textDim
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(popup.f * 0.68)
                    text: "Always: Esc closes or clears, Delete takes songs out of a playlist, Ctrl A selects all, F11 full screen"
                }
                Row {
                    id: buttons

                    anchors.right: parent.right
                    spacing: Math.round(popup.u * 0.5)

                    Repeater {
                        model: [{ t: "Standard keys", main: false }, { t: "Close", main: true }]

                        Rectangle {
                            id: footButton

                            required property var modelData

                            color: modelData.main ? (footArea.pressed ? Qt.darker(root.player.accent, 1.2) : root.player.accent) : (footArea.containsMouse ? "#33333d" : "transparent")
                            height: foot.height
                            opacity: modelData.main || Object.keys(root.chosen).length > 0 ? 1 : 0.35
                            radius: height / 2
                            width: footText.implicitWidth + Math.round(popup.u * 2)

                            Text {
                                id: footText

                                anchors.centerIn: parent
                                color: footButton.modelData.main ? "#111111" : "#e0e0e6"
                                font.pixelSize: Math.round(popup.f * 0.85)
                                font.weight: footButton.modelData.main ? Font.DemiBold : Font.Normal
                                text: footButton.modelData.t
                            }
                            MouseArea {
                                id: footArea

                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: {
                                    root.waiting = "";
                                    root.note = "";
                                    if (footButton.modelData.main)
                                        popup.close();
                                    else
                                        root.store({});
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
