import "../" as Skin
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls 2.12

// SOURCE screen (modelled on the XDJ-RX3): on the left the sticks that are plugged in and
// FOLDERS (the own music folders), each with a switch. Everything that is on is shown together
// in BROWSE, PLAYLIST and SEARCH. On the right INFO about the chosen one; the music folders are
// managed there (ADD FOLDER / REMOVE).
Rectangle {
    id: root

    // Blocks touches for the main window below (BEAT FX etc.).
    MouseArea {
        acceptedButtons: Qt.AllButtons
        anchors.fill: parent
        preventStealing: true
        onWheel: wheel => wheel.accepted = true
    }
    // Given by the main window: the sticks { slot, id, key, title, path, on }, the music folders
    // { path, trackCount, rekordbox } and whether they are on.
    property var sticks: []
    property var folders: []
    property bool foldersOn: false
    // The chosen row: a stick, or FOLDERS (the last row).
    property int selected: 0
    readonly property int rows: root.sticks.length + 1
    readonly property bool foldersSelected: root.selected >= root.sticks.length
    readonly property var stick: root.foldersSelected ? null : root.sticks[root.selected]

    signal stickToggled(string key)
    signal foldersToggled
    // A folder was added or removed.
    signal foldersChangedByUser
    // The sizes below are made for the tablet (about 540 high): smaller screens (phones)
    // get the whole screen scaled down, so that nothing is cut off.
    readonly property real s: Math.max(0.5, Math.min(1.0, root.height / 540, root.width / 480))
    property var info: ({ present: false })
    property string pickerPath: ""
    // Root of the device's own storage (Android: internal storage, Windows: the user folder)
    // and its name (TABLET / PC), from the platform layer.
    readonly property var ownStorage: Mixxx.DeviceStatus.tabletInfo()
    property var pickerFolders: []
    property string pickerMessage: ""
    property string removePath: ""
    // FLX4: BROWSE knob turned / pressed while SOURCE is shown.
    function step(delta) {
        root.selected = ((root.selected + delta) % root.rows + root.rows) % root.rows;
        deviceList.positionViewAtIndex(root.selected, ListView.Contain);
    }
    function toggleRow(row) {
        if (row < root.sticks.length)
            root.stickToggled(root.sticks[row].key);
        else if (root.folders.length > 0)
            root.foldersToggled();
    }
    function toggleSelected() {
        root.toggleRow(root.selected);
    }

    // EJECT: the stick of the selected slot. Tracks of it that are loaded onto a stopped deck are
    // unloaded first; while a deck plays one, nothing happens (message).
    property string ejectMessage: ""
    function showEjectMessage(text) {
        root.ejectMessage = text;
        ejectMessageTimer.restart();
    }
    function ejectSelected() {
        if (!root.stick)
            return;
        const slot = root.stick.slot;
        const details = Mixxx.DeviceStatus.stickInfo(slot);
        if (!details.present)
            return;
        const marker = String(details.id).toLowerCase();
        const unload = [];
        for (let deck = 1; deck <= 4; ++deck) {
            const group = "[Channel" + deck + "]";
            const player = Mixxx.PlayerManager.getPlayer(group);
            const track = player ? player.currentTrack : null;
            if (!track)
                continue;
            let url = String(track.trackLocationUrl);
            try {
                url = decodeURIComponent(url);
            } catch (e) {
            }
            if (url.toLowerCase().indexOf(marker) < 0)
                continue;
            const playing = Qt.createQmlObject('import Mixxx 1.0 as Mixxx; Mixxx.ControlProxy { group: "' + group + '"; key: "play" }', root);
            const isPlaying = playing.value > 0;
            playing.destroy();
            if (isPlaying) {
                root.showEjectMessage("STOP DECK " + deck + " FIRST");
                return;
            }
            unload.push(group);
        }
        unload.forEach(group => {
            const eject = Qt.createQmlObject('import Mixxx 1.0 as Mixxx; Mixxx.ControlProxy { group: "' + group + '"; key: "eject" }', root);
            eject.value = 1;
            eject.value = 0;
            eject.destroy();
        });
        const result = Mixxx.DeviceStatus.ejectStick(slot);
        if (result === 0)
            root.showEjectMessage("SAFE TO UNPLUG");
        else if (result === 2)
            root.showEjectMessage("EJECT THE STICK IN THE SYSTEM SETTINGS");
        else
            root.showEjectMessage("CANNOT EJECT: FILES IN USE");
    }
    Timer {
        id: ejectMessageTimer

        interval: 6000
        onTriggered: root.ejectMessage = ""
    }

    function formatBytes(bytes) {
        if (!bytes || bytes <= 0)
            return "-";
        const gb = bytes / (1024 * 1024 * 1024);
        return gb >= 100 ? Math.round(gb) + " GB" : gb.toFixed(1) + " GB";
    }
    function refresh() {
        root.info = root.stick ? Mixxx.DeviceStatus.stickInfo(root.stick.slot) : root.ownStorage;
    }
    function enterPicker(name) {
        root.pickerPath = root.pickerPath + "/" + name;
        root.pickerFolders = Mixxx.DeviceStatus.subDirectories(root.pickerPath);
        root.pickerMessage = "";
    }
    function pickerUp() {
        if (root.pickerPath === root.ownStorage.path)
            return;
        const cut = root.pickerPath.lastIndexOf("/");
        root.pickerPath = cut > 0 ? root.pickerPath.substring(0, cut) : root.ownStorage.path;
        root.pickerFolders = Mixxx.DeviceStatus.subDirectories(root.pickerPath);
        root.pickerMessage = "";
    }
    function openPicker() {
        root.pickerPath = root.ownStorage.path;
        root.pickerFolders = Mixxx.DeviceStatus.subDirectories(root.pickerPath);
        root.pickerMessage = "";
        folderPicker.open();
    }
    function addCurrentFolder() {
        // Result codes of the library: 0 = ok
        // file:// + /storage/... on Android, file:/// + C:/... on Windows.
        const result = Mixxx.Library.addSource(
                (root.pickerPath.startsWith("/") ? "file://" : "file:///") + root.pickerPath);
        if (result === 0) {
            Mixxx.Library.rescanLibrary();
            folderPicker.close();
            root.foldersChangedByUser();
        } else if (result === 1) {
            root.pickerMessage = "This folder is already in the library.";
        } else {
            root.pickerMessage = "This folder cannot be added.";
        }
    }

    color: "#101010"
    onSelectedChanged: refresh()
    onSticksChanged: {
        if (root.selected > root.sticks.length)
            root.selected = root.sticks.length;
        refresh();
    }
    onVisibleChanged: {
        if (visible)
            refresh();
    }

    // Everything except the popups, scaled down on small screens.
    Item {
        id: page

        height: root.height / root.s
        scale: root.s
        transformOrigin: Item.TopLeft
        width: root.width / root.s

    // ---- Devices ----
    Item {
        id: deviceColumn

        width: page.width * 0.42

        anchors {
            bottom: parent.bottom
            bottomMargin: 14
            left: parent.left
            leftMargin: 14
            top: parent.top
            topMargin: 14
        }

        Text {
            id: deviceTitle

            color: "#ffffff"
            font.bold: true
            font.pixelSize: 26
            text: "SOURCE"
        }
        Text {
            id: noStick

            color: "#6a6a6a"
            font.pixelSize: 17
            text: "No USB stick"
            visible: root.sticks.length === 0

            anchors {
                left: parent.left
                top: deviceTitle.bottom
                topMargin: 8
            }
        }
        ListView {
            id: deviceList

            boundsBehavior: Flickable.StopAtBounds
            clip: true
            model: root.rows
            spacing: 8

            anchors {
                bottom: parent.bottom
                left: parent.left
                right: parent.right
                top: noStick.visible ? noStick.bottom : deviceTitle.bottom
                topMargin: 8
            }

            delegate: Rectangle {
                id: deviceRow

                required property int index
                readonly property bool isFolders: index >= root.sticks.length
                readonly property var stick: isFolders ? null : root.sticks[index]
                readonly property bool on: isFolders ? root.foldersOn && root.folders.length > 0 : stick.on

                border.color: root.selected === index ? "#1fb0f0" : "#3a3a3a"
                border.width: root.selected === index ? 3 : 1
                color: root.selected === index ? "#10293f" : "#1a1a1a"
                height: 92
                width: ListView.view.width - 2
                // Scaled down the list would cut off the left border.
                x: 1

                // device icon: a small drive
                Rectangle {
                    id: deviceIcon

                    anchors {
                        left: parent.left
                        leftMargin: 16
                        verticalCenter: parent.verticalCenter
                    }
                    border.color: deviceRow.on ? "#ffffff" : "#5a5a5a"
                    border.width: 2
                    color: !deviceRow.on ? "transparent" : (deviceRow.isFolders ? "#1f6fe0" : "#27a8e0")
                    height: 44
                    radius: 4
                    width: 60

                    Text {
                        anchors.centerIn: parent
                        color: deviceRow.on ? "#000000" : "#8a8a8a"
                        font.bold: true
                        font.pixelSize: 18
                        text: deviceRow.isFolders ? "DIR" : "USB"
                    }
                }
                TapHandler {
                    gesturePolicy: TapHandler.WithinBounds

                    onTapped: root.selected = deviceRow.index
                }
                Column {
                    anchors {
                        left: deviceIcon.right
                        leftMargin: 14
                        right: deviceSwitch.left
                        rightMargin: 10
                        verticalCenter: parent.verticalCenter
                    }

                    Text {
                        color: deviceRow.on ? "#ffffff" : "#8a8a8a"
                        elide: Text.ElideRight
                        font.bold: true
                        font.pixelSize: 24
                        text: deviceRow.isFolders ? "FOLDERS" : deviceRow.stick.title
                        width: parent.width
                    }
                    Text {
                        color: "#9a9a9a"
                        elide: Text.ElideRight
                        font.pixelSize: 17
                        text: !deviceRow.isFolders ? "USB " + deviceRow.stick.slot
                            : root.folders.length === 0 ? "No folder added"
                            : root.folders.length === 1 ? "1 music folder" : root.folders.length + " music folders"
                        width: parent.width
                    }
                }
                // ON / OFF
                Rectangle {
                    id: deviceSwitch

                    border.color: deviceRow.on ? "#1fb0f0" : "#5a5a5a"
                    border.width: 2
                    color: deviceRow.on ? "#1f6fe0" : "#202020"
                    height: 52
                    opacity: deviceRow.isFolders && root.folders.length === 0 ? 0.4 : 1
                    radius: 4
                    width: 84

                    anchors {
                        right: parent.right
                        rightMargin: 14
                        verticalCenter: parent.verticalCenter
                    }

                    Text {
                        anchors.centerIn: parent
                        color: "#ffffff"
                        font.bold: true
                        font.pixelSize: 20
                        text: deviceRow.on ? "ON" : "OFF"
                    }
                    TapHandler {
                        // Only the switch, not the row below it.
                        gesturePolicy: TapHandler.ReleaseWithinBounds

                        onTapped: {
                            const row = deviceRow.index;
                            root.selected = row;
                            root.toggleRow(row);
                        }
                    }
                }
            }
        }
    }

    // ---- INFO ----
    Rectangle {
        id: infoPanel

        // Width of the two buttons at the bottom (both fit next to each other).
        readonly property real buttonWidth: Math.min(220, Math.floor((width - 2 * 14 - 12) / 2))

        border.color: "#3a3a3a"
        color: "#141414"

        anchors {
            bottom: parent.bottom
            bottomMargin: 14
            left: deviceColumn.right
            leftMargin: 14
            right: parent.right
            rightMargin: 14
            top: parent.top
            topMargin: 14
        }

        Text {
            id: infoTitle

            color: "#8a8a8a"
            font.bold: true
            font.pixelSize: 20
            text: "INFO"

            anchors {
                left: parent.left
                leftMargin: 14
                top: parent.top
                topMargin: 10
            }
        }
        // Nothing connected.
        Text {
            anchors.centerIn: parent
            color: "#6a6a6a"
            font.bold: true
            font.pixelSize: 30
            text: "NO DEVICE"
            visible: !root.foldersSelected && !root.info.present
        }
        Column {
            id: infoColumn

            spacing: 10
            visible: root.foldersSelected || root.info.present

            anchors {
                left: parent.left
                leftMargin: 14
                right: parent.right
                rightMargin: 14
                top: infoTitle.bottom
                topMargin: 10
            }

            Text {
                color: "#ffffff"
                elide: Text.ElideRight
                font.bold: true
                font.pixelSize: 26
                text: root.foldersSelected ? "MUSIC FOLDERS" : (root.info.label || (root.stick ? root.stick.title : ""))
                width: parent.width
            }
            Text {
                color: "#9a9a9a"
                elide: Text.ElideMiddle
                font.pixelSize: 16
                text: root.info.path ? root.info.path : ""
                visible: !root.foldersSelected
                width: parent.width
            }
            // Capacity
            Rectangle {
                visible: !root.foldersSelected
                border.color: "#4a4a4a"
                color: "#101010"
                height: 14
                width: parent.width

                Rectangle {
                    color: "#27a8e0"
                    height: parent.height
                    width: root.info.total > 0 ? parent.width * (1 - root.info.free / root.info.total) : 0
                }
            }
            Text {
                color: "#cfcfcf"
                font.pixelSize: 17
                text: root.formatBytes(root.info.free) + " free of " + root.formatBytes(root.info.total)
                visible: !root.foldersSelected
            }
            Text {
                color: "#8a8a8a"
                font.pixelSize: 16
                text: root.foldersSelected ? "ON shows all these folders together with the sticks that are on."
                    : "Everything that is ON is shown together in BROWSE, PLAYLIST and SEARCH."
                width: parent.width
                wrapMode: Text.WordWrap
            }
        }
        // Own music folders.
        ListView {
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            model: root.folders
            spacing: 8
            visible: root.foldersSelected

            ScrollBar.vertical: ScrollBar {
            }

            anchors {
                bottom: infoButtons.top
                bottomMargin: 10
                left: parent.left
                leftMargin: 14
                right: parent.right
                rightMargin: 14
                top: infoColumn.bottom
                topMargin: 10
            }

            delegate: Rectangle {
                    id: folderRow

                    required property var modelData

                    border.color: "#3a3a3a"
                    color: "#1a1a1a"
                    height: 46
                    width: ListView.view.width

                    Text {
                        anchors {
                            left: parent.left
                            leftMargin: 10
                            right: removeButton.left
                            rightMargin: 8
                            verticalCenter: parent.verticalCenter
                        }
                        color: root.foldersOn ? "#ffffff" : "#8a8a8a"
                        elide: Text.ElideMiddle
                        font.pixelSize: 16
                        text: folderRow.modelData.path + "  (" + folderRow.modelData.trackCount + ")"
                    }
                    Rectangle {
                        id: removeButton

                        border.color: "#8a3a3a"
                        color: removeTap.pressed ? "#5a2a2a" : "#2a1a1a"
                        height: 34
                        width: 90

                        anchors {
                            right: parent.right
                            rightMargin: 8
                            verticalCenter: parent.verticalCenter
                        }

                        Text {
                            anchors.centerIn: parent
                            color: "#ffffff"
                            font.pixelSize: 15
                            text: "REMOVE"
                        }
                        TapHandler {
                            id: removeTap

                            onTapped: {
                                root.removePath = folderRow.modelData.path;
                                confirmRemove.open();
                            }
                        }
                    }
            }
        }
        Text {
            color: "#ffb040"
            font.bold: true
            font.pixelSize: 18
            text: root.ejectMessage
            visible: root.ejectMessage !== ""

            anchors {
                bottom: parent.bottom
                bottomMargin: 84
                horizontalCenter: parent.horizontalCenter
            }
        }
        // Buttons at the bottom of the INFO panel.
        Row {
            id: infoButtons

            spacing: 12
            visible: root.foldersSelected || root.info.present

            anchors {
                bottom: parent.bottom
                bottomMargin: 14
                horizontalCenter: parent.horizontalCenter
            }

            Rectangle {
                border.color: "#1f8fe0"
                border.width: 2
                color: addTap.pressed ? "#10293f" : "#141414"
                height: 56
                visible: root.foldersSelected
                width: infoPanel.buttonWidth

                Text {
                    anchors.centerIn: parent
                    color: "#1fb0f0"
                    font.bold: true
                    font.pixelSize: Math.min(20, Math.floor(infoPanel.buttonWidth / 8))
                    text: "ADD FOLDER"
                }
                TapHandler {
                    id: addTap

                    onTapped: root.openPicker()
                }
            }
            Rectangle {
                border.color: "#8a5a1a"
                border.width: 2
                color: ejectTap.pressed ? "#3a2a10" : "#141414"
                height: 56
                visible: !root.foldersSelected
                width: infoPanel.buttonWidth

                Text {
                    anchors.centerIn: parent
                    color: "#ffb040"
                    font.bold: true
                    font.pixelSize: Math.min(20, Math.floor(infoPanel.buttonWidth / 8))
                    text: "EJECT"
                }
                TapHandler {
                    id: ejectTap

                    onTapped: root.ejectSelected()
                }
            }
        }
    }

    }

    // ---- Folder picker ----
    Skin.FitPopup {
        // ESC closes it (keyboard focus while open).
        focus: true
        id: folderPicker

        closePolicy: Popup.CloseOnEscape
        designHeight: 500
        modal: true
        designWidth: 720

        background: Rectangle {
            border.color: "#5a5a5a"
            color: "#141414"
        }

        Column {
            anchors.fill: parent
            spacing: 10

            Text {
                color: "#ffffff"
                font.bold: true
                font.pixelSize: 22
                text: "Choose a music folder"
            }
            Text {
                color: "#1fb0f0"
                elide: Text.ElideMiddle
                font.pixelSize: 17
                text: root.pickerPath
                width: parent.width
            }
            ListView {
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                clip: true
                flickDeceleration: 2500
                height: 340
                maximumFlickVelocity: 6000
                width: parent.width

                ScrollBar.vertical: ScrollBar {
                    policy: ScrollBar.AlwaysOn
                }

                header: Rectangle {
                    border.color: "#3a3a3a"
                    color: "#1a1a1a"
                    height: 46
                    width: ListView.view.width

                    Text {
                        anchors {
                            left: parent.left
                            leftMargin: 12
                            verticalCenter: parent.verticalCenter
                        }
                        color: "#9a9a9a"
                        font.pixelSize: 18
                        text: "↑  .."
                    }
                    TapHandler {
                        onTapped: root.pickerUp()
                    }
                }
                model: root.pickerFolders

                delegate: Rectangle {
                    required property string modelData

                    border.color: "#2a2a2a"
                    color: "#141414"
                    height: 46
                    width: ListView.view.width

                    Text {
                        anchors {
                            left: parent.left
                            leftMargin: 12
                            right: parent.right
                            rightMargin: 12
                            verticalCenter: parent.verticalCenter
                        }
                        color: "#ffffff"
                        elide: Text.ElideRight
                        font.pixelSize: 18
                        text: parent.modelData
                    }
                    TapHandler {
                        onTapped: root.enterPicker(parent.modelData)
                    }
                }
            }
            Text {
                color: "#ff8a6a"
                font.pixelSize: 16
                text: root.pickerMessage
                visible: root.pickerMessage.length > 0
            }
            Row {
                spacing: 12

                Rectangle {
                    color: "#1f6fe0"
                    height: 50
                    width: 280

                    Text {
                        anchors.centerIn: parent
                        color: "#ffffff"
                        font.bold: true
                        font.pixelSize: 18
                        text: "SELECT THIS FOLDER"
                    }
                    TapHandler {
                        onTapped: root.addCurrentFolder()
                    }
                }
                Rectangle {
                    border.color: "#5a5a5a"
                    color: "#202020"
                    height: 50
                    width: 160

                    Text {
                        anchors.centerIn: parent
                        color: "#ffffff"
                        font.pixelSize: 18
                        text: "CANCEL"
                    }
                    TapHandler {
                        onTapped: folderPicker.close()
                    }
                }
            }
        }
    }

    // ---- Confirm removing a folder ----
    Skin.FitPopup {
        // ESC closes it (keyboard focus while open).
        focus: true
        id: confirmRemove

        closePolicy: Popup.CloseOnEscape
        designHeight: 230
        modal: true
        designWidth: 560

        background: Rectangle {
            border.color: "#5a5a5a"
            color: "#141414"
        }

        Column {
            anchors.fill: parent
            spacing: 14

            Text {
                color: "#ffffff"
                font.bold: true
                font.pixelSize: 22
                text: "Remove this folder?"
            }
            Text {
                color: "#cfcfcf"
                elide: Text.ElideMiddle
                font.pixelSize: 16
                text: root.removePath
                width: parent.width
            }
            Text {
                color: "#9a9a9a"
                font.pixelSize: 15
                text: "Its tracks disappear from the library. The files stay where they are."
                width: parent.width
                wrapMode: Text.WordWrap
            }
            Row {
                spacing: 12

                Rectangle {
                    border.color: "#5a5a5a"
                    color: "#c0392b"
                    height: 50
                    width: 160

                    Text {
                        anchors.centerIn: parent
                        color: "#ffffff"
                        font.bold: true
                        font.pixelSize: 18
                        text: "REMOVE"
                    }
                    TapHandler {
                        onTapped: {
                            Mixxx.Library.removeLibraryDirectory(root.removePath);
                            confirmRemove.close();
                            root.foldersChangedByUser();
                        }
                    }
                }
                Rectangle {
                    border.color: "#5a5a5a"
                    color: "#202020"
                    height: 50
                    width: 160

                    Text {
                        anchors.centerIn: parent
                        color: "#ffffff"
                        font.pixelSize: 18
                        text: "CANCEL"
                    }
                    TapHandler {
                        onTapped: confirmRemove.close()
                    }
                }
            }
        }
    }
}
