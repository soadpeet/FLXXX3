import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls 2.12
import "Kit.js" as Kit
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

    function playlists(count) {
        return count + (count === 1 ? " playlist" : " playlists");
    }
    function clear() {
        checked = {};
        checkedCount = 0;
    }

    DJ.KitWindow {
        id: popup

        locked: root.running
        title: "Export"

        Text {
            anchors.right: parent.right
            anchors.rightMargin: 52
            color: Kit.dim
            font.pixelSize: 13
            height: 40
            text: "CDJ-3000, CDJ-2000NXS2, XDJ  ·  like a USB export of rekordbox"
            verticalAlignment: Text.AlignVCenter
        }

        // ---- left: the playlists ----
        Rectangle {
            id: listCard

            color: "#08ffffff"
            radius: 16

            anchors {
                bottom: parent.bottom
                left: parent.left
                right: side.left
                rightMargin: 20
                top: parent.top
                topMargin: popup.top
            }

            DJ.KitTitle {
                height: 32
                text: root.checkedCount > 0 ? root.playlists(root.checkedCount) + " chosen" : "Choose playlists"
                verticalAlignment: Text.AlignVCenter
                x: 20
                y: 14
            }
            DJ.KitPill {
                anchors.right: parent.right
                anchors.rightMargin: 16
                enabled: !root.running
                text: "Clear"
                visible: root.checkedCount > 0
                y: 14
                onClicked: root.clear()
            }
            ListView {
                id: listView

                boundsBehavior: Flickable.StopAtBounds
                clip: true
                enabled: !root.running
                model: root.lists
                opacity: enabled ? 1 : 0.5
                spacing: 2

                ScrollBar.vertical: DJ.KitScroll {}

                anchors {
                    bottomMargin: 10
                    fill: parent
                    leftMargin: 8
                    rightMargin: 4
                    topMargin: 58
                }

                delegate: Rectangle {
                    id: listRow

                    required property var modelData
                    required property int index
                    readonly property bool on: !!root.checked[modelData.id]

                    color: listTap.containsMouse ? "#0dffffff" : "transparent"
                    height: 44
                    radius: 10
                    width: listView.width - 14

                    DJ.KitCheck {
                        id: listCheck

                        anchors.verticalCenter: parent.verticalCenter
                        on: listRow.on
                        x: 12 + listRow.modelData.depth * 24
                    }
                    DJ.PlayerIcon {
                        id: listIcon

                        anchors.left: listCheck.right
                        anchors.leftMargin: 14
                        anchors.verticalCenter: parent.verticalCenter
                        color: listRow.modelData.folder ? Kit.accent : Kit.dim
                        height: 17
                        name: listRow.modelData.folder ? "folder" : "list"
                        width: 17
                    }
                    Text {
                        anchors.left: listIcon.right
                        anchors.leftMargin: 10
                        anchors.right: countText.left
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        color: Kit.text
                        elide: Text.ElideRight
                        font.pixelSize: 14
                        font.weight: listRow.modelData.folder ? Font.DemiBold : Font.Normal
                        text: listRow.modelData.name
                    }
                    Text {
                        id: countText

                        anchors.right: parent.right
                        anchors.rightMargin: 14
                        anchors.verticalCenter: parent.verticalCenter
                        color: Kit.dim
                        font.pixelSize: 13
                        text: listRow.modelData.folder ? "" : listRow.modelData.count
                    }
                    MouseArea {
                        id: listTap

                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        hoverEnabled: true
                        onClicked: root.toggle(listRow.index)
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                color: Kit.dim
                font.pixelSize: 15
                text: "No playlists in the library."
                visible: root.lists.length === 0
            }
        }

        // ---- right: where to ----
        Item {
            id: side

            width: 340

            anchors {
                bottom: parent.bottom
                right: parent.right
                top: listCard.top
            }

            DJ.KitCard {
                enabled: !root.running
                opacity: enabled ? 1 : 0.5

                DJ.KitTitle {
                    text: "Target"
                }
                ListView {
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    height: Math.min(contentHeight, 256)
                    // The sticks, and a folder that was chosen by hand.
                    model: root.drives.concat(root.target !== "" && !root.drives.some(d => d.root === root.target) ? [{ root: root.target, folder: true }] : [])
                    spacing: 8
                    visible: count > 0
                    width: parent.width

                    delegate: Rectangle {
                        id: drive

                        required property var modelData
                        readonly property bool active: root.target === modelData.root
                        readonly property bool folder: modelData.folder === true

                        color: active ? Kit.tint(Kit.accent, 0.16) : driveTap.containsMouse ? "#1affffff" : Kit.soft
                        height: 58
                        radius: 12
                        width: ListView.view.width

                        DJ.PlayerIcon {
                            anchors.verticalCenter: parent.verticalCenter
                            color: drive.active ? Kit.accent : Kit.dim
                            height: 20
                            name: drive.folder ? "folder" : "usb"
                            width: 20
                            x: 14
                        }
                        Column {
                            anchors.left: parent.left
                            anchors.leftMargin: 46
                            anchors.right: driveCheck.left
                            anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 2

                            Text {
                                color: Kit.text
                                elide: Text.ElideRight
                                font.pixelSize: 14
                                font.weight: Font.DemiBold
                                text: drive.folder ? drive.modelData.root.replace(/[\\/]+$/, "").split(/[\\/]/).pop()
                                    : (drive.modelData.name !== "" ? drive.modelData.name : "Drive") + "  (" + drive.modelData.root.replace(/\/$/, "") + ")"
                                width: parent.width
                            }
                            Text {
                                color: Kit.dim
                                elide: drive.folder ? Text.ElideMiddle : Text.ElideRight
                                font.pixelSize: 12
                                text: drive.folder ? drive.modelData.root : drive.modelData.freeGb.toFixed(1) + " GB free of " + drive.modelData.sizeGb.toFixed(1) + " GB"
                                width: parent.width
                            }
                        }
                        DJ.KitCheck {
                            id: driveCheck

                            anchors.right: parent.right
                            anchors.rightMargin: 14
                            anchors.verticalCenter: parent.verticalCenter
                            on: drive.active
                        }
                        MouseArea {
                            id: driveTap

                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            hoverEnabled: true
                            onClicked: root.target = drive.modelData.root
                        }
                    }
                }
                DJ.KitHint {
                    text: "No stick found. Plug one in and click Refresh, or choose a folder."
                    visible: root.drives.length === 0
                }
                Row {
                    spacing: 8

                    DJ.KitPill {
                        icon: "sync"
                        text: "Refresh"
                        onClicked: root.refreshDrives()
                    }
                    DJ.KitPill {
                        icon: "folder"
                        text: "Folder …"
                        onClicked: {
                            if (folderDialog.item)
                                folderDialog.item.open();
                        }
                    }
                }
                DJ.KitHint {
                    color: root.targetKind === "rekordbox" ? Kit.warn : Kit.dim
                    text: root.targetKind === "rekordbox"
                        ? "There is a rekordbox library on it. It is moved aside (PIONEER/rekordbox-before-flxxx3-…), nothing is deleted. The players then show the playlists of FLXXX3."
                        : root.targetKind === "flxxx3"
                          ? "FLXXX3 exported here before. The playlists are added; one of the same name in the same folder is replaced. Songs already there are not copied again."
                          : "Songs go to Contents, the library to PIONEER."
                    visible: root.target !== ""
                }
            }

            // ---- bottom: what is going on, and the big button ----
            Column {
                anchors.bottom: parent.bottom
                spacing: 12
                width: parent.width

                Text {
                    readonly property string state: Mixxx.PcSync.exportState

                    color: state === "error" ? Kit.warn : state === "done" ? Kit.good : Kit.text
                    elide: Text.ElideRight
                    font.pixelSize: 13
                    horizontalAlignment: Text.AlignHCenter
                    maximumLineCount: 5
                    text: state !== "" ? Mixxx.PcSync.exportText : ""
                    visible: text !== ""
                    width: parent.width
                    wrapMode: Text.WordWrap
                }
                DJ.KitBar {
                    value: Mixxx.PcSync.exportProgress
                    visible: root.running
                    width: parent.width
                }
                DJ.KitPill {
                    enabled: root.running || (root.checkedCount > 0 && root.target !== "")
                    height: 50
                    main: !root.running
                    size: 15
                    text: root.running ? "Stop" : root.checkedCount > 0 ? "Export " + root.playlists(root.checkedCount) : "Export"
                    width: parent.width
                    onClicked: {
                        if (root.running)
                            Mixxx.PcSync.cancelCdjExport();
                        else
                            Mixxx.PcSync.startCdjExport(root.target, root.chosenIds());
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
