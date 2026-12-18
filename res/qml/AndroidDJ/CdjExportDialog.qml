import "../" as Skin
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls 2.12
import "." as DJ

// EXPORT FOR CDJ (computer, PREPARATION, sidebar): playlists onto a stick or into a folder, laid
// out like rekordbox does it (Contents, PIONEER/rekordbox/export.pdb, PIONEER/USBANLZ).
// Left the playlists (a folder ticks everything inside), right where to.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Item {
    id: root

    readonly property bool opened: popup.opened
    readonly property bool running: Mixxx.PcSync.exportState === "running"
    // [{id, name, depth, folder, parent, count}]
    property var lists: []
    // id -> true
    property var checked: ({})
    property int checkedCount: 0
    property var drives: []
    // The target: root of a drive or a folder.
    property string target: ""
    readonly property string targetKind: target !== "" ? Mixxx.PcSync.exportTargetKind(target) : ""

    function open() {
        lists = Mixxx.PcSync.exportPlaylists();
        refreshDrives();
        if (target === "" && drives.length === 1)
            target = drives[0].root;
        popup.open();
    }
    function refreshDrives() {
        drives = Mixxx.PcSync.exportDrives();
    }
    // A folder: everything inside it as well.
    function toggle(index) {
        const entry = lists[index];
        const on = !checked[entry.id];
        const next = Object.assign({}, checked);
        next[entry.id] = on;
        if (entry.folder) {
            for (let i = index + 1; i < lists.length && lists[i].depth > entry.depth; ++i)
                next[lists[i].id] = on;
        }
        checked = next;
        let count = 0;
        for (const e of lists) {
            if (!e.folder && checked[e.id])
                ++count;
        }
        checkedCount = count;
    }
    function chosenIds() {
        const ids = [];
        for (const e of lists) {
            if (!e.folder && checked[e.id])
                ids.push(e.id);
        }
        return ids;
    }

    Skin.FitPopup {
        id: popup

        // ESC closes it (not while it runs).
        closePolicy: root.running ? Popup.NoAutoClose : Popup.CloseOnEscape
        designHeight: 680
        designWidth: 1000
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
            text: "EXPORT FOR CDJ"
        }
        Text {
            anchors.baseline: title.baseline
            anchors.left: title.right
            anchors.leftMargin: 16
            color: "#9a9a9a"
            font.pixelSize: 14
            text: "CDJ-3000, CDJ-2000NXS2, XDJ  ·  like a USB export of rekordbox"
        }

        // ---- left: the playlists ----
        Column {
            id: leftColumn

            spacing: 6
            width: 470

            anchors {
                bottom: footer.top
                bottomMargin: 14
                left: parent.left
                top: title.bottom
                topMargin: 18
            }

            DJ.FieldLabel {
                font.pixelSize: 15
                text: "PLAYLISTS" + (root.checkedCount > 0 ? "  ·  " + root.checkedCount + " chosen" : "")
            }
            Rectangle {
                border.color: "#3a3a3a"
                color: "#0e0e0e"
                height: parent.height - 30
                width: parent.width

                ListView {
                    id: listView

                    anchors.fill: parent
                    anchors.margins: 1
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    enabled: !root.running
                    model: root.lists

                    ScrollBar.vertical: ScrollBar {}

                    delegate: Rectangle {
                        required property var modelData
                        required property int index
                        readonly property bool on: !!root.checked[modelData.id]

                        color: rowTap.pressed ? "#2a2a32" : (index % 2 ? "#121214" : "#0e0e0e")
                        height: 38
                        width: listView.width

                        Rectangle {
                            id: box

                            anchors.verticalCenter: parent.verticalCenter
                            border.color: parent.on ? "#c040ff" : "#6a6a6a"
                            border.width: 2
                            color: parent.on ? "#c040ff" : "transparent"
                            height: 20
                            radius: 3
                            width: 20
                            x: 10 + parent.modelData.depth * 22

                            Text {
                                anchors.centerIn: parent
                                color: "#ffffff"
                                font.bold: true
                                font.pixelSize: 14
                                text: "✓"
                                visible: parent.parent.on
                            }
                        }
                        Text {
                            anchors.left: box.right
                            anchors.leftMargin: 10
                            anchors.right: countText.left
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            color: "#ffffff"
                            elide: Text.ElideRight
                            font.bold: parent.modelData.folder
                            font.pixelSize: 16
                            text: (parent.modelData.folder ? "▸ " : "") + parent.modelData.name
                        }
                        Text {
                            id: countText

                            anchors.right: parent.right
                            anchors.rightMargin: 14
                            anchors.verticalCenter: parent.verticalCenter
                            color: "#8a8a8a"
                            font.pixelSize: 14
                            text: parent.modelData.folder ? "" : parent.modelData.count
                        }
                        TapHandler {
                            id: rowTap

                            onTapped: root.toggle(parent.index)
                        }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    color: "#8a8a8a"
                    font.pixelSize: 15
                    text: "No playlists in the library."
                    visible: root.lists.length === 0
                }
            }
        }

        // ---- right: where to ----
        Column {
            enabled: !root.running
            spacing: 8

            anchors {
                left: leftColumn.right
                leftMargin: 24
                right: parent.right
                top: leftColumn.top
            }

            DJ.FieldLabel {
                font.pixelSize: 15
                text: "TARGET"
            }
            Repeater {
                model: root.drives

                Rectangle {
                    required property var modelData
                    readonly property bool active: root.target === modelData.root

                    border.color: active ? "#c040ff" : "#4a4a4a"
                    border.width: active ? 2 : 1
                    color: driveTap.pressed ? "#3a3a3a" : "#222226"
                    height: 54
                    width: parent.width

                    Column {
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        anchors.right: parent.right
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter

                        Text {
                            color: "#ffffff"
                            elide: Text.ElideRight
                            font.bold: true
                            font.pixelSize: 16
                            text: (parent.parent.modelData.name !== "" ? parent.parent.modelData.name : "Drive") + "  (" + parent.parent.modelData.root.replace(/\/$/, "") + ")"
                            width: parent.width
                        }
                        Text {
                            color: "#9a9a9a"
                            font.pixelSize: 13
                            text: parent.parent.modelData.freeGb.toFixed(1) + " GB free of " + parent.parent.modelData.sizeGb.toFixed(1) + " GB"
                                + (parent.parent.modelData.kind === "rekordbox" ? "  ·  rekordbox library on it"
                                   : parent.parent.modelData.kind === "flxxx3" ? "  ·  FLXXX3 export on it" : "")
                        }
                    }
                    TapHandler {
                        id: driveTap

                        onTapped: root.target = parent.modelData.root
                    }
                }
            }
            Text {
                color: "#8a8a8a"
                font.pixelSize: 14
                text: "No stick found. Plug one in and tap REFRESH, or choose a folder."
                visible: root.drives.length === 0
                width: parent.width
                wrapMode: Text.WordWrap
            }
            Row {
                spacing: 8

                Repeater {
                    model: ["REFRESH", "FOLDER …"]

                    Rectangle {
                        required property string modelData

                        border.color: "#5a5a5a"
                        color: smallTap.pressed ? "#3a3a3a" : "#202020"
                        height: 44
                        width: 150

                        Text {
                            anchors.centerIn: parent
                            color: "#ffffff"
                            font.pixelSize: 15
                            text: parent.modelData
                        }
                        TapHandler {
                            id: smallTap

                            onTapped: {
                                if (parent.modelData === "REFRESH")
                                    root.refreshDrives();
                                else if (folderDialog.item)
                                    folderDialog.item.open();
                            }
                        }
                    }
                }
            }
            Item {
                height: 6
                width: 1
            }
            Text {
                color: "#cfcfcf"
                elide: Text.ElideMiddle
                font.pixelSize: 15
                text: root.target !== "" ? "To: " + root.target : "No target chosen."
                width: parent.width
            }
            Text {
                color: root.targetKind === "rekordbox" ? "#ffb040" : "#9a9a9a"
                font.pixelSize: 14
                text: root.targetKind === "rekordbox"
                    ? "There is a rekordbox library on it. It is moved aside (PIONEER/rekordbox-before-flxxx3-…), nothing is deleted; the players then show the playlists of FLXXX3."
                    : root.targetKind === "flxxx3"
                      ? "FLXXX3 exported here before: the playlists are added (one of the same name in the same folder is replaced). Songs already there are not copied again."
                      : root.target !== "" ? "Songs go to Contents, the library to PIONEER." : ""
                visible: text !== ""
                width: parent.width
                wrapMode: Text.WordWrap
            }
        }

        // ---- bottom: progress and buttons ----
        Item {
            id: footer

            height: 110

            anchors {
                bottom: parent.bottom
                left: parent.left
                right: parent.right
            }

            Rectangle {
                id: bar

                color: "#2a2a2a"
                height: 8
                visible: Mixxx.PcSync.exportState !== ""
                width: parent.width

                Rectangle {
                    color: Mixxx.PcSync.exportState === "error" ? "#ff6060" : (Mixxx.PcSync.exportState === "done" ? "#3ad06a" : "#c040ff")
                    height: parent.height
                    width: parent.width * Math.max(0, Math.min(1, Mixxx.PcSync.exportProgress))
                }
            }
            Text {
                anchors.left: parent.left
                anchors.right: buttons.left
                anchors.rightMargin: 16
                anchors.top: bar.bottom
                anchors.topMargin: 8
                color: Mixxx.PcSync.exportState === "error" ? "#ff8080" : "#cfcfcf"
                elide: Text.ElideRight
                font.pixelSize: 14
                maximumLineCount: 4
                text: Mixxx.PcSync.exportState !== "" ? Mixxx.PcSync.exportText : ""
                wrapMode: Text.WordWrap
            }
            Row {
                id: buttons

                anchors.bottom: parent.bottom
                anchors.right: parent.right
                spacing: 10

                Rectangle {
                    readonly property bool ready: root.running || (root.checkedCount > 0 && root.target !== "")

                    border.color: ready ? "#c040ff" : "#3a3a3a"
                    color: goTap.pressed ? "#3a2a44" : "#202020"
                    height: 54
                    opacity: ready ? 1 : 0.5
                    width: 200

                    Text {
                        anchors.centerIn: parent
                        color: "#ffffff"
                        font.bold: true
                        font.pixelSize: 18
                        text: root.running ? "STOP" : "EXPORT"
                    }
                    TapHandler {
                        id: goTap

                        enabled: parent.ready
                        onTapped: {
                            if (root.running)
                                Mixxx.PcSync.cancelCdjExport();
                            else
                                Mixxx.PcSync.startCdjExport(root.target, root.chosenIds());
                        }
                    }
                }
                Rectangle {
                    border.color: "#5a5a5a"
                    color: closeTap.pressed ? "#3a3a3a" : "#202020"
                    height: 54
                    opacity: root.running ? 0.4 : 1
                    width: 160

                    Text {
                        anchors.centerIn: parent
                        color: "#ffffff"
                        font.pixelSize: 18
                        text: "CLOSE"
                    }
                    TapHandler {
                        id: closeTap

                        enabled: !root.running
                        onTapped: popup.close()
                    }
                }
            }
        }
    }
    // Done: the drives again (free space, what is on them).
    Connections {
        function onExportChanged() {
            if (Mixxx.PcSync.exportState === "done" && popup.opened)
                root.refreshDrives();
        }

        target: Mixxx.PcSync
    }
    Loader {
        id: folderDialog

        active: Qt.platform.os !== "android"
        source: "LibraryFolderDialog.qml"

        onLoaded: item.title = "Folder for the CDJ export"

        Connections {
            function onChosen(path) {
                root.target = path;
            }

            ignoreUnknownSignals: true
            target: folderDialog.item
        }
    }
}
