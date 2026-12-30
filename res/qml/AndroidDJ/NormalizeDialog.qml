import "../" as Skin
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls 2.12
import "." as DJ

// NORMALIZE (computer, PREPARATION, sidebar): the loudest drop of songs to the same loudness, in
// the files themselves. First everything is measured, then the list says what would change, then
// it is changed; the originals are kept and can be brought back (see QmlNormalizerProxy).
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Item {
    id: root

    required property var player
    readonly property bool opened: popup.opened
    readonly property bool busy: Mixxx.Normalizer.running !== ""
    // Which songs: "selected", "list", "library".
    property string scope: "list"
    property var urls: []
    property var rows: []
    // Which rows are shown: "all", "change", "ok", "no".
    property string filter: "all"
    // Songs the user has taken out (url -> true).
    property var skipped: ({})
    property real target: -8
    // The question before the files are changed ("normalize", "undo", or "").
    property string question: ""
    property string error: ""
    // The songs of apply() that was asked for.
    readonly property var chosen: root.rows.filter(r => r.state === "change" && !root.skipped[r.url])
    readonly property var counts: {
        const count = { all: root.rows.length, change: 0, ok: 0, no: 0, open: 0 };
        for (const r of root.rows)
            count[r.state]++;
        return count;
    }
    onBusyChanged: {
        if (!root.busy)
            root.refresh();
    }
    readonly property var shownRows: root.filter === "all" ? root.rows : root.rows.filter(r => r.state === root.filter)

    function open() {
        const saved = parseFloat(Mixxx.Config.androidSetting("normalize_target", "-8"));
        target = isFinite(saved) ? Math.max(-16, Math.min(-5, saved)) : -8;
        question = "";
        error = "";
        if (!busy) {
            skipped = {};
            setScope(player.selectedCount > 0 ? "selected" : player.simpleList.length > 0 ? "list" : "library");
        }
        popup.open();
    }
    function urlsOf(which) {
        const tracks = which === "selected" ? player.selectedTracks() : which === "list" ? player.simpleList : player.pcAll;
        const seen = {};
        const list = [];
        for (const t of tracks) {
            const url = String(t.url || "");
            if (url !== "" && !seen[url]) {
                seen[url] = true;
                list.push(url);
            }
        }
        return list;
    }
    function setScope(which) {
        scope = which;
        filter = "all";
        question = "";
        urls = urlsOf(which);
        refresh();
    }
    function setTarget(value) {
        target = Math.max(-16, Math.min(-5, value));
        question = "";
        Mixxx.Config.setAndroidSetting("normalize_target", String(target));
        refresh();
    }
    function refresh() {
        rows = Mixxx.Normalizer.rows(urls, target);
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
    function gigabytes(list) {
        let bytes = 0;
        for (const r of list)
            bytes += r.size;
        return bytes >= 1e9 ? (bytes / 1e9).toFixed(1) + " GB" : Math.max(1, Math.round(bytes / 1e6)) + " MB";
    }
    function start() {
        error = question === "undo" ? Mixxx.Normalizer.undo()
                                    : Mixxx.Normalizer.apply(chosen.map(r => r.url), target);
        question = "";
    }
    function signed(value) {
        return (value > 0.05 ? "+" : value < -0.05 ? "−" : "") + Math.abs(value).toFixed(1);
    }
    function lufs(value) {
        return (value < 0 ? "−" : "") + Math.abs(value).toFixed(1);
    }

    component Button: Rectangle {
        id: button

        property string text: ""
        property bool main: false
        property bool active: false
        signal clicked

        border.color: main || active ? "#c040ff" : "#5a5a5a"
        border.width: active ? 2 : 1
        color: buttonTap.pressed ? "#3a3a3a" : active ? "#2c2034" : "#202020"
        height: 40
        opacity: enabled ? 1 : 0.4
        width: buttonText.implicitWidth + 28

        Text {
            id: buttonText

            anchors.centerIn: parent
            color: "#ffffff"
            font.bold: button.main
            font.pixelSize: 15
            text: button.text
        }
        TapHandler {
            id: buttonTap

            onTapped: button.clicked()
        }
    }

    Skin.FitPopup {
        id: popup

        closePolicy: root.busy ? Popup.NoAutoClose : Popup.CloseOnEscape
        designHeight: 700
        designWidth: 1060
        focus: true
        modal: true

        background: Rectangle {
            border.color: "#5a5a5a"
            color: "#141414"
        }

        Text {
            id: title

            color: "#ffffff"
            font.bold: true
            font.pixelSize: 22
            text: "NORMALIZE"
        }
        Text {
            anchors.baseline: title.baseline
            anchors.left: title.right
            anchors.leftMargin: 16
            color: "#9a9a9a"
            font.pixelSize: 14
            text: "The loudest drop of every song gets the same loudness. Name, tags, cues and beat grid stay."
        }

        // ---- which songs, how loud ----
        Row {
            id: scopeRow

            anchors.left: parent.left
            anchors.top: title.bottom
            anchors.topMargin: 16
            enabled: !root.busy
            spacing: 8

            Button {
                active: root.scope === "selected"
                enabled: root.player.selectedCount > 0
                text: "Selected songs (" + root.player.selectedCount + ")"
                onClicked: root.setScope("selected")
            }
            Button {
                active: root.scope === "list"
                enabled: root.player.simpleList.length > 0
                text: "This list"
                onClicked: root.setScope("list")
            }
            Button {
                active: root.scope === "library"
                text: "Whole library"
                onClicked: root.setScope("library")
            }
        }
        Row {
            anchors.right: parent.right
            anchors.top: scopeRow.top
            enabled: !root.busy
            spacing: 8

            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: "#cfcfcf"
                font.pixelSize: 15
                text: "Drop"
            }
            Button {
                enabled: root.target > -16
                text: "−"
                width: 40
                onClicked: root.setTarget(root.target - 0.5)
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: "#ffffff"
                font.bold: true
                font.pixelSize: 18
                horizontalAlignment: Text.AlignHCenter
                text: root.lufs(root.target) + " LUFS"
                width: 110
            }
            Button {
                enabled: root.target < -5
                text: "+"
                width: 40
                onClicked: root.setTarget(root.target + 0.5)
            }
        }

        // ---- the songs ----
        Row {
            id: filterRow

            anchors.left: parent.left
            anchors.top: scopeRow.bottom
            anchors.topMargin: 14
            spacing: 8

            Repeater {
                model: [
                    { key: "all", text: "All" },
                    { key: "change", text: "Will change" },
                    { key: "ok", text: "Fits" },
                    { key: "open", text: "Not measured" },
                    { key: "no", text: "Not possible" }
                ]

                Button {
                    required property var modelData

                    active: root.filter === modelData.key
                    height: 32
                    text: modelData.text + "  " + root.counts[modelData.key]
                    onClicked: root.filter = modelData.key
                }
            }
        }
        Item {
            id: head

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: filterRow.bottom
            anchors.topMargin: 10
            height: 22

            Text {
                color: "#8a8a8a"
                font.pixelSize: 13
                text: "SONG"
                x: 44
            }
            Repeater {
                model: [{ at: 430, text: "DROP NOW" }, { at: 300, text: "CHANGE" }, { at: 190, text: "AFTER" }]

                Text {
                    required property var modelData

                    color: "#8a8a8a"
                    font.pixelSize: 13
                    horizontalAlignment: Text.AlignRight
                    text: modelData.text
                    width: 100
                    x: head.width - modelData.at
                }
            }
        }
        Rectangle {
            border.color: "#3a3a3a"
            color: "#0e0e0e"

            anchors {
                bottom: footer.top
                bottomMargin: 12
                left: parent.left
                right: parent.right
                top: head.bottom
            }

            ListView {
                id: listView

                anchors.fill: parent
                anchors.margins: 1
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                model: root.shownRows

                ScrollBar.vertical: ScrollBar {}

                delegate: Rectangle {
                    id: rowItem

                    required property var modelData
                    required property int index
                    readonly property bool change: modelData.state === "change"
                    readonly property bool on: change && !root.skipped[modelData.url]

                    color: index % 2 ? "#121214" : "#0e0e0e"
                    height: 34
                    width: listView.width

                    Rectangle {
                        id: box

                        anchors.verticalCenter: parent.verticalCenter
                        border.color: rowItem.on ? "#c040ff" : "#6a6a6a"
                        border.width: 2
                        color: rowItem.on ? "#c040ff" : "transparent"
                        height: 20
                        radius: 3
                        visible: rowItem.change
                        width: 20
                        x: 12

                        Text {
                            anchors.centerIn: parent
                            color: "#ffffff"
                            font.bold: true
                            font.pixelSize: 14
                            text: "✓"
                            visible: rowItem.on
                        }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: rowItem.on || !rowItem.change ? "#ffffff" : "#8a8a8a"
                        elide: Text.ElideMiddle
                        font.pixelSize: 15
                        text: rowItem.modelData.file
                        width: rowItem.width - 440 - x
                        x: 44
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#cfcfcf"
                        font.pixelSize: 15
                        horizontalAlignment: Text.AlignRight
                        text: rowItem.modelData.drop !== undefined ? root.lufs(rowItem.modelData.drop) : ""
                        width: 100
                        x: rowItem.width - 430
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: !rowItem.on ? "#8a8a8a" : rowItem.modelData.change < 0 ? "#ffb040" : "#3ad06a"
                        font.bold: rowItem.on
                        font.pixelSize: 15
                        horizontalAlignment: Text.AlignRight
                        text: rowItem.change ? root.signed(rowItem.modelData.change) + " dB" : ""
                        width: 100
                        x: rowItem.width - 300
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#cfcfcf"
                        font.pixelSize: 15
                        horizontalAlignment: Text.AlignRight
                        text: rowItem.change ? root.lufs(rowItem.modelData.after) : ""
                        width: 100
                        x: rowItem.width - 190
                    }
                    // Why not, or that it cannot get as loud as wanted.
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#8a8a8a"
                        elide: Text.ElideRight
                        font.pixelSize: 13
                        horizontalAlignment: Text.AlignRight
                        text: rowItem.modelData.state === "no" ? rowItem.modelData.note
                            : rowItem.modelData.state === "open" ? "not measured"
                            : rowItem.modelData.state === "ok" ? (rowItem.modelData.note !== "" ? rowItem.modelData.note : "fits") : ""
                        width: 270
                        x: rowItem.width - 290
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#8a8a8a"
                        font.pixelSize: 13
                        horizontalAlignment: Text.AlignRight
                        text: rowItem.change ? (rowItem.modelData.note !== "" ? "peak!" : rowItem.modelData.kind) : ""
                        width: 60
                        x: rowItem.width - 80
                    }
                    TapHandler {
                        enabled: rowItem.change && !root.busy
                        onTapped: root.toggle(rowItem.modelData)
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                color: "#8a8a8a"
                font.pixelSize: 15
                text: "No songs here."
                visible: root.shownRows.length === 0
            }
        }

        // ---- bottom: progress, question, buttons ----
        Item {
            id: footer

            height: 96

            anchors {
                bottom: parent.bottom
                left: parent.left
                right: parent.right
            }

            Rectangle {
                id: bar

                color: "#2a2a2a"
                height: 8
                visible: root.busy
                width: parent.width

                Rectangle {
                    color: "#c040ff"
                    height: parent.height
                    width: parent.width * (Mixxx.Normalizer.total > 0 ? Mixxx.Normalizer.done / Mixxx.Normalizer.total : 0)
                }
            }
            Text {
                anchors.left: parent.left
                anchors.right: buttons.left
                anchors.rightMargin: 16
                anchors.top: bar.bottom
                anchors.topMargin: 6
                color: root.error !== "" ? "#ff8080" : root.question !== "" ? "#ffb040" : "#cfcfcf"
                elide: Text.ElideRight
                font.pixelSize: 14
                maximumLineCount: 4
                text: {
                    const n = Mixxx.Normalizer;
                    if (n.running !== "") {
                        const what = { measuring: "Measuring", writing: "Changing", undoing: "Bringing back" }[n.running];
                        return what + " " + Math.min(n.done + 1, n.total) + " of " + n.total + " …";
                    }
                    if (root.error !== "")
                        return root.error;
                    if (root.question === "normalize")
                        return root.chosen.length + (root.chosen.length === 1 ? " file" : " files") + " will be changed. The originals are saved first ("
                            + root.gigabytes(root.chosen) + ", in Documents/FLXXX3-Backups).";
                    if (root.question === "undo")
                        return "Bring back " + n.lastRun.count + (n.lastRun.count === 1 ? " original" : " originals") + " of " + n.lastRun.time + "?";
                    if (n.summary !== "")
                        return n.summary + (n.problems.length > 0 ? "\n" + n.problems.slice(0, 2).join("\n") + (n.problems.length > 2 ? "\n…" : "") : "");
                    if (root.counts.open > 0)
                        return "MEASURE reads the songs, nothing is changed yet.";
                    return "";
                }
                wrapMode: Text.WordWrap
            }
            Row {
                id: buttons

                anchors.bottom: parent.bottom
                anchors.right: parent.right
                spacing: 10

                Button {
                    height: 50
                    text: "STOP"
                    visible: root.busy
                    onClicked: Mixxx.Normalizer.stop()
                }
                Button {
                    height: 50
                    main: true
                    text: root.question === "undo" ? "YES, BRING BACK" : "YES, CHANGE"
                    visible: !root.busy && root.question !== ""
                    onClicked: root.start()
                }
                Button {
                    height: 50
                    text: "NO"
                    visible: !root.busy && root.question !== ""
                    onClicked: root.question = ""
                }
                Button {
                    height: 50
                    text: "UNDO"
                    visible: !root.busy && root.question === "" && !!Mixxx.Normalizer.lastRun.count
                    onClicked: {
                        root.error = "";
                        root.question = "undo";
                    }
                }
                Button {
                    height: 50
                    main: true
                    text: "MEASURE " + root.counts.open
                    visible: !root.busy && root.question === "" && root.counts.open > 0
                    onClicked: {
                        root.error = "";
                        Mixxx.Normalizer.measure(root.urls);
                    }
                }
                Button {
                    enabled: root.chosen.length > 0
                    height: 50
                    main: true
                    text: "NORMALIZE " + root.chosen.length
                    visible: !root.busy && root.question === ""
                    onClicked: {
                        root.error = "";
                        root.question = "normalize";
                    }
                }
                Button {
                    height: 50
                    text: "CLOSE"
                    visible: !root.busy && root.question === ""
                    onClicked: popup.close()
                }
            }
        }
    }
    Connections {
        // The files are different now: their waveforms are drawn again (the ones of rekordbox stay).
        function onFilesChanged(urls) {
            Mixxx.Analysis.redrawWaveforms(urls);
        }

        target: Mixxx.Normalizer
    }
}
