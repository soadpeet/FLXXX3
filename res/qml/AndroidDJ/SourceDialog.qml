import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls 2.12
import "Kit.js" as Kit
import "." as DJ

// SOURCE (computer, sidebar): the music folders of the library. Left the folders (dropped from the
// Explorer, picked or browsed), right the scan, the check of the library and what rekordbox has.
// The work is done by the folder dialog of PlayerView (logic), which the phone shows itself.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Item {
    id: root

    required property var player
    required property var logic
    // The running scan: new tracks so far and the file it is at.
    property int scanCount: 0
    property string scanFile: ""
    readonly property bool opened: popup.opened
    readonly property bool browsing: logic.page === "browse"
    readonly property bool scanning: Mixxx.Library.libraryScanActive
    readonly property int marked: logic.selected.length
    readonly property int songs: {
        let n = 0;
        for (const f of logic.folders)
            n += f.trackCount || 0;
        return n;
    }

    function open() {
        popup.open();
    }
    // The numbers of the folders again after a scan.
    onScanningChanged: {
        if (!scanning && opened && !browsing)
            logic.folders = Mixxx.Library.libraryDirectories();
    }
    function close() {
        popup.close();
    }
    function folders(count) {
        return count + (count === 1 ? " folder" : " folders");
    }
    function addDropped(urls) {
        const paths = [];
        for (let i = 0; i < urls.length; i++)
            paths.push(decodeURIComponent(String(urls[i])).replace(/^file:\/\/\/(?=[A-Za-z]:)/, "").replace(/^file:/, "").replace(/\/+$/, ""));
        logic.selected = paths;
        logic.addSelected();
    }

    DJ.KitWindow {
        id: popup

        designHeight: 760
        designWidth: 1080
        title: "Source"

        // ---- left: the folders ----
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

            // What the list shows, or the way back while browsing.
            Row {
                id: listTitle

                spacing: 10
                x: root.browsing ? 14 : 20
                y: 14

                DJ.KitRound {
                    height: 32
                    icon: "back"
                    visible: root.browsing
                    onClicked: {
                        if (root.logic.path === root.logic.ownStorage.path)
                            root.logic.openList();
                        else
                            root.logic.up();
                    }
                }
                DJ.KitTitle {
                    elide: Text.ElideLeft
                    height: 32
                    text: root.browsing ? root.logic.path : root.marked > 0 ? root.folders(root.marked) + " marked" : "Music folders"
                    verticalAlignment: Text.AlignVCenter
                    width: Math.min(implicitWidth, 260)
                }
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 16
                enabled: !root.logic.busy
                spacing: 8
                y: 14

                DJ.KitPill {
                    text: "Browse here"
                    visible: !root.browsing && root.marked === 0
                    onClicked: root.logic.browse(root.logic.ownStorage.path)
                }
                DJ.KitPill {
                    icon: "plus"
                    main: true
                    text: "Add folders"
                    visible: !root.browsing && root.marked === 0 && Qt.platform.os === "windows"
                    // Later: choosing changes these buttons.
                    onClicked: Qt.callLater(root.player.pickMusicFolders)
                }
                DJ.KitPill {
                    text: "Cancel"
                    visible: root.browsing || root.marked > 0
                    onClicked: root.logic.openList()
                }
                DJ.KitPill {
                    danger: true
                    text: root.logic.removeArmed ? "Really remove" : "Remove " + root.folders(root.marked)
                    visible: !root.browsing && root.marked > 0 && !root.logic.busy
                    onClicked: root.logic.removeSelected()
                }
                DJ.KitPill {
                    main: true
                    text: root.marked > 0 ? "Add " + root.folders(root.marked) : "Use this folder"
                    visible: root.browsing
                    onClicked: root.logic.addSelected()
                }
            }
            ListView {
                id: listView

                boundsBehavior: Flickable.StopAtBounds
                clip: true
                model: root.browsing ? root.logic.subFolders : root.logic.folders
                spacing: 2

                ScrollBar.vertical: DJ.KitScroll {}

                anchors {
                    bottomMargin: 44
                    fill: parent
                    leftMargin: 8
                    rightMargin: 4
                    topMargin: 58
                }

                delegate: Rectangle {
                    id: folderRow

                    required property var modelData
                    readonly property string text: root.browsing ? String(modelData) : String(modelData.path || modelData).replace(/\\/g, "/")
                    readonly property string fullPath: root.browsing ? root.logic.path + "/" + text : String(modelData.path || modelData)
                    readonly property bool missing: !root.browsing && modelData.missing === true
                    readonly property bool on: root.logic.selected.indexOf(fullPath) >= 0

                    color: on ? Kit.tint(Kit.accent, 0.1) : folderTap.containsMouse ? "#0dffffff" : "transparent"
                    height: root.browsing ? 44 : 56
                    radius: 10
                    width: listView.width - 14

                    DJ.KitCheck {
                        id: folderCheck

                        anchors.verticalCenter: parent.verticalCenter
                        on: folderRow.on
                        x: 12
                    }
                    DJ.PlayerIcon {
                        id: folderIcon

                        anchors.left: folderCheck.right
                        anchors.leftMargin: 14
                        anchors.verticalCenter: parent.verticalCenter
                        color: folderRow.missing ? Kit.dim : Kit.accent
                        height: 19
                        name: "folder"
                        width: 19
                    }
                    Column {
                        anchors.left: folderIcon.right
                        anchors.leftMargin: 12
                        anchors.right: folderCount.left
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 2

                        Text {
                            color: folderRow.missing ? Kit.dim : Kit.text
                            elide: Text.ElideRight
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                            text: folderRow.text.replace(/\/+$/, "").split("/").pop()
                            width: parent.width
                        }
                        Text {
                            color: Kit.dim
                            elide: Text.ElideMiddle
                            font.pixelSize: 12
                            text: folderRow.text
                            visible: !root.browsing
                            width: parent.width
                        }
                    }
                    Text {
                        id: folderCount

                        anchors.right: parent.right
                        anchors.rightMargin: 14
                        anchors.verticalCenter: parent.verticalCenter
                        color: folderRow.missing ? Kit.warn : Kit.dim
                        font.pixelSize: 13
                        text: root.browsing ? "" : folderRow.missing ? "Folder not found" : (folderRow.modelData.trackCount || 0) + " songs"
                    }
                    // Browsing: the name opens the folder, the tick chooses it.
                    DJ.PlayerIcon {
                        anchors.right: parent.right
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        color: Kit.dim
                        height: 16
                        name: "back"
                        rotation: 180
                        visible: root.browsing
                        width: 16
                    }
                    MouseArea {
                        id: folderTap

                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        enabled: !root.logic.busy
                        hoverEnabled: true
                        onClicked: mouse => {
                            if (!root.browsing || mouse.x < folderCheck.x + folderCheck.width + 8)
                                root.logic.toggle(folderRow.fullPath);
                            else
                                root.logic.browse(folderRow.fullPath);
                        }
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                color: Kit.text
                font.pixelSize: 19
                font.weight: Font.DemiBold
                text: root.browsing ? "No folders in here" : "Drop music folders here"
                visible: listView.count === 0
            }
            Text {
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 16
                anchors.left: parent.left
                anchors.leftMargin: 20
                anchors.right: parent.right
                anchors.rightMargin: 20
                color: root.logic.removeArmed || root.logic.message !== "" ? Kit.warn : Kit.dim
                elide: Text.ElideRight
                font.pixelSize: 12
                text: root.logic.removeArmed ? "Click again: the folder leaves the library, its files stay."
                    : root.logic.message !== "" ? root.logic.message
                    : root.browsing ? "A click on the tick chooses a folder, a click on its name opens it."
                    : "Folders can also be dropped here from the Explorer."
            }
            DJ.KitDropFrame {
                active: dropArea.containsDrag
                anchors.fill: parent
                visible: listView.count === 0 || dropArea.containsDrag
            }
        }

        // ---- right: scan, check, rekordbox ----
        Column {
            id: side

            spacing: 12
            width: 340

            anchors {
                right: parent.right
                top: listCard.top
            }

            DJ.KitCard {
                DJ.KitTitle {
                    text: "Library"
                }
                Row {
                    spacing: 8

                    Text {
                        id: songsText

                        color: Kit.text
                        font.pixelSize: 26
                        font.weight: Font.DemiBold
                        text: root.songs
                    }
                    Text {
                        anchors.baseline: songsText.baseline
                        color: Kit.dim
                        font.pixelSize: 13
                        text: "songs in " + root.folders(root.logic.folders.length)
                    }
                }
                Column {
                    spacing: 8
                    visible: root.logic.busy || root.scanning || root.player.matching
                    width: parent.width

                    DJ.KitHint {
                        color: Kit.text
                        text: root.logic.busy ? "Adding the folders …"
                            : root.scanning ? "Scanning …" + (root.scanCount > 0 ? "  " + root.scanCount + " new songs" : "")
                            : "Finding the songs of the PC …"
                    }
                    DJ.KitBar {
                        endless: true
                        width: parent.width
                    }
                    DJ.KitHint {
                        elide: Text.ElideMiddle
                        text: root.scanFile
                        visible: root.scanning && text !== ""
                        wrapMode: Text.NoWrap
                    }
                }
                DJ.KitPill {
                    enabled: root.logic.folders.length > 0
                    icon: "sync"
                    text: "Scan now"
                    visible: !root.scanning && !root.logic.busy
                    onClicked: Qt.callLater(() => root.player.menuAction("rescan"))
                }
                DJ.KitHint {
                    text: "All folders are scanned at every start: new, changed, moved and missing songs."
                }
            }
            DJ.KitCard {
                visible: root.player.oneLibrary

                DJ.KitTitle {
                    text: "Tidy up"
                }
                Row {
                    spacing: 8

                    DJ.KitPill {
                        icon: "check"
                        text: "Check library"
                        onClicked: {
                            popup.close();
                            root.player.openCheck("missing");
                        }
                    }
                    DJ.KitPill {
                        icon: "search"
                        text: "Duplicates"
                        onClicked: {
                            popup.close();
                            root.player.openCheck("dupes");
                        }
                    }
                }
            }
            DJ.KitCard {
                visible: root.player.oneLibrary

                DJ.KitTitle {
                    text: "rekordbox"
                }
                DJ.KitHint {
                    text: "Adds what it knows about these songs: beat grid, cues, stars, playlists."
                }
                DJ.KitHint {
                    text: Mixxx.PcSync.outsideCount + " of its songs are not in these folders, they show only in playlists:"
                    visible: Mixxx.PcSync.outsideCount > 0
                }
                Column {
                    spacing: 2
                    visible: Mixxx.PcSync.outsideCount > 0
                    width: parent.width

                    Repeater {
                        model: Mixxx.PcSync.outsideFolders.slice(0, 3)

                        DJ.KitHint {
                            required property string modelData

                            color: Kit.text
                            elide: Text.ElideMiddle
                            text: modelData
                            wrapMode: Text.NoWrap
                        }
                    }
                    DJ.KitHint {
                        text: "and " + root.folders(Mixxx.PcSync.outsideFolders.length - 3) + " more"
                        visible: Mixxx.PcSync.outsideFolders.length > 3
                    }
                }
                DJ.KitHint {
                    text: Mixxx.PcSync.ownCount + " songs are not in rekordbox. FLXXX3 analyses them itself."
                    visible: Mixxx.PcSync.ownCount > 0
                }
            }
        }

        // Folders from the Explorer. Always a copy for the Explorer (see ConvertDialog).
        DropArea {
            id: dropArea

            anchors.fill: parent
            enabled: root.opened && !root.logic.busy
            z: 10

            onDropped: drop => {
                if (!drop.hasUrls)
                    return;
                drop.accept(Qt.CopyAction);
                root.addDropped(drop.urls);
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
}
