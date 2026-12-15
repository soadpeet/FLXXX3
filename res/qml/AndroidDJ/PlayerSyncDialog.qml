import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode: WLAN SYNC between FLXXX3 on the computer and on the phone.
//
// Pairing happens once (a 6-digit code shown on the computer). After that:
//   computer: "Connect phone" -> waits for the phone (animation)
//   phone:    "Connect to PC" -> looks for the computer (animation)
//   both:     a check when connected, then "Sync now" (on either side).
Popup {
    // ESC closes it (keyboard focus while open).
    focus: true
    id: dialog

    // The PlayerView (colours, units, device name).
    required property var player
    readonly property real u: player.u
    readonly property real f: player.f
    readonly property var sync: Mixxx.PcSync
    readonly property bool isServer: sync.serverAvailable
    readonly property color accent: player.accent
    readonly property color good: "#33d17a"
    property var xmlInfo: ({})
    property int secondsLeft: 0
    // Computer: the pairing page (code for a new phone) instead of the connect page.
    property bool pairingPage: false
    // Phone, not paired: the address field when no computer was found or the user wants it.
    property bool manualAddress: false
    property string chosenHost: ""
    // Computer: the list of paired phones (behind a link).
    property bool showPhones: false

    // "waiting" / "searching", "connected", "failed" (the big picture in the middle).
    readonly property string phase: isServer
        ? (sync.sessionPhone !== "" ? "connected" : "waiting")
        : (sync.connectState === "connected" ? "connected" : sync.connectState === "failed" ? "failed" : "searching")

    // A wide button (MouseArea: the tap must not reach the list below the dialog).
    component WideButton: Rectangle {
        id: wide

        property bool main: false
        property bool active: true
        property int lines: 1
        property alias text: wideText.text
        signal clicked

        color: main ? (wideArea.pressed ? Qt.darker(dialog.accent, 1.2) : dialog.accent) : (wideArea.pressed ? "#3a3a44" : "#2a2a32")
        height: Math.round(dialog.u * 2.8)
        opacity: active ? 1 : 0.4
        radius: height / 2
        width: parent ? parent.width : 100

        Text {
            id: wideText

            anchors.centerIn: parent
            color: wide.main ? "#111111" : "#ffffff"
            elide: Text.ElideRight
            font.pixelSize: Math.round(dialog.f * 0.95)
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            maximumLineCount: wide.lines
            width: Math.min(implicitWidth, wide.width - Math.round(dialog.u * 1.2))
            wrapMode: wide.lines > 1 ? Text.Wrap : Text.NoWrap
        }
        MouseArea {
            id: wideArea

            anchors.fill: parent
            enabled: wide.active
            onClicked: wide.clicked()
        }
    }
    // A small text button (links at the bottom).
    component LinkText: Text {
        id: link

        property bool danger: false
        signal clicked

        color: linkArea.pressed ? "#ffffff" : (danger ? "#e05050" : "#b4b4be")
        font.pixelSize: Math.round(dialog.f * 0.85)

        MouseArea {
            id: linkArea

            anchors.fill: parent
            anchors.margins: -Math.round(dialog.u * 0.5)
            onClicked: link.clicked()
        }
    }
    component Field: TextField {
        id: field

        color: "#ffffff"
        font.pixelSize: Math.round(dialog.f * 1.0)
        placeholderTextColor: "#6a6a73"

        background: Rectangle {
            border.color: field.activeFocus ? dialog.accent : "#3a3a44"
            border.width: 1
            color: "#15151a"
            implicitHeight: Math.round(dialog.u * 2.8)
            radius: Math.round(dialog.u * 0.5)
        }
    }
    component Hint: Text {
        color: "#9a9aa3"
        font.pixelSize: Math.round(dialog.f * 0.85)
        horizontalAlignment: Text.AlignHCenter
        width: parent ? parent.width : 100
        wrapMode: Text.Wrap
    }

    function host() {
        return dialog.manualAddress || dialog.sync.foundComputers.length === 0 ? hostField.text.trim() : dialog.chosenHost;
    }
    function tryPair() {
        if (dialog.host() === "" || codeField.text.trim().length !== 6)
            return;
        codeField.focus = false;
        Qt.inputMethod.hide();
        dialog.sync.pair(dialog.host(), codeField.text, "FLXXX3 " + dialog.player.deviceName());
    }
    function startPhonePairing() {
        dialog.manualAddress = false;
        dialog.chosenHost = "";
        codeField.text = "";
        if (hostField.text === "")
            hostField.text = dialog.sync.pcHost;
        dialog.sync.discover();
    }

    modal: true
    padding: Math.round(u * 1.4)
    parent: Overlay.overlay
    width: Math.min(parent ? parent.width - 2 * u : 600, u * 26)
    x: parent ? Math.round((parent.width - width) / 2) : 0
    // At the top: the keyboard of the system fits below.
    y: Math.round(u * 3) + player.popupTopInset

    background: Rectangle {
        border.color: "#26262e"
        border.width: 1
        color: "#121216"
        radius: Math.round(dialog.u * 1.0)

        // Taps on free space of the dialog stay in the dialog.
        MouseArea {
            acceptedButtons: Qt.AllButtons
            anchors.fill: parent
        }
    }
    Overlay.modal: Rectangle {
        color: "#c0000000"
    }

    onOpened: {
        dialog.pairingPage = false;
        dialog.showPhones = false;
        if (dialog.isServer) {
            dialog.xmlInfo = dialog.sync.checkXml();
            dialog.sync.startWaiting();
            // No phone paired yet: straight to the code.
            if (dialog.sync.pairedDevices.length === 0) {
                dialog.pairingPage = true;
                dialog.sync.newPairingCode();
            }
            dialog.secondsLeft = dialog.sync.pairingSecondsLeft();
        } else if (dialog.sync.paired) {
            dialog.sync.connectToPc();
        } else {
            dialog.startPhonePairing();
        }
    }
    onClosed: {
        if (dialog.isServer)
            dialog.sync.stopWaiting();
        else
            dialog.sync.disconnectFromPc();
    }

    Timer {
        interval: 1000
        repeat: true
        running: dialog.opened && dialog.isServer
        onTriggered: dialog.secondsLeft = dialog.sync.pairingSecondsLeft()
    }
    Connections {
        function onClientChanged() {
            // Phone: the first computer that answers is chosen.
            const found = dialog.sync.foundComputers;
            if (dialog.chosenHost === "" && found.length > 0)
                dialog.chosenHost = found[0].host;
        }
        function onServerChanged() {
            // Computer: a phone was paired: back to the connect page (it connects at once).
            if (dialog.pairingPage && dialog.sync.sessionPhone !== "")
                dialog.pairingPage = false;
        }

        target: dialog.sync
    }

    contentItem: Column {
        spacing: Math.round(dialog.u * 0.9)

        // ---- title with close ----
        Item {
            height: Math.round(dialog.u * 2.2)
            width: parent.width

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                color: "#ffffff"
                font.pixelSize: Math.round(dialog.f * 1.25)
                font.weight: Font.DemiBold
                text: dialog.isServer ? (dialog.pairingPage ? "Pair new phone" : "Connect phone")
                                      : (dialog.sync.paired ? "Connect to PC" : "Pair with PC")
            }
            DJ.PlayerIcon {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                color: closeArea.pressed ? "#ffffff" : "#9a9aa3"
                height: Math.round(dialog.u * 1.3)
                name: "close"
                width: height

                MouseArea {
                    id: closeArea

                    anchors.fill: parent
                    anchors.margins: -Math.round(dialog.u * 0.6)
                    onClicked: dialog.close()
                }
            }
        }

        // ================= the connection (computer and paired phone) =================
        Column {
            spacing: Math.round(dialog.u * 0.9)
            visible: dialog.isServer ? !dialog.pairingPage : dialog.sync.paired
            width: parent.width

            // The big picture: rings while waiting / searching, a check when connected.
            Item {
                id: stage

                readonly property real size: Math.round(dialog.u * 9)

                height: size
                width: parent.width

                // Waiting / searching: rings go out from the middle.
                Repeater {
                    model: 3

                    Rectangle {
                        id: ring

                        required property int index

                        anchors.centerIn: parent
                        border.color: dialog.accent
                        border.width: Math.max(2, Math.round(dialog.u * 0.12))
                        color: "transparent"
                        height: stage.size
                        opacity: 0
                        radius: width / 2
                        scale: 0.3
                        visible: dialog.phase !== "connected" && dialog.phase !== "failed"
                        width: stage.size

                        SequentialAnimation {
                            loops: Animation.Infinite
                            running: dialog.opened && ring.visible

                            PauseAnimation {
                                duration: ring.index * 600
                            }
                            ParallelAnimation {
                                NumberAnimation {
                                    duration: 1800
                                    from: 0.3
                                    property: "scale"
                                    target: ring
                                    to: 1.0
                                }
                                NumberAnimation {
                                    duration: 1800
                                    from: 0.8
                                    property: "opacity"
                                    target: ring
                                    to: 0
                                }
                            }
                            PauseAnimation {
                                duration: (2 - ring.index) * 600
                            }
                        }
                    }
                }
                // The middle: the other device, a check or "!".
                Rectangle {
                    id: badge

                    anchors.centerIn: parent
                    color: dialog.phase === "connected" ? dialog.good : dialog.phase === "failed" ? "#3a2a1a" : "#1e1e24"
                    border.color: dialog.phase === "failed" ? "#e0a040" : (dialog.phase === "connected" ? dialog.good : dialog.accent)
                    border.width: Math.max(2, Math.round(dialog.u * 0.12))
                    height: Math.round(stage.size * 0.42)
                    radius: width / 2
                    width: height

                    DJ.PlayerIcon {
                        anchors.centerIn: parent
                        color: dialog.phase === "connected" ? "#0b1a10" : "#ffffff"
                        height: Math.round(parent.height * 0.5)
                        lineWidth: Math.max(2, width * 0.1)
                        name: dialog.phase === "connected" ? "check" : (dialog.isServer ? "phone" : "pc")
                        visible: dialog.phase !== "failed"
                        width: height
                    }
                    Text {
                        anchors.centerIn: parent
                        color: "#e0a040"
                        font.pixelSize: Math.round(parent.height * 0.5)
                        font.weight: Font.Bold
                        text: "!"
                        visible: dialog.phase === "failed"
                    }
                    // A small jump when the connection is there.
                    SequentialAnimation {
                        id: popIn

                        NumberAnimation {
                            duration: 140
                            property: "scale"
                            target: badge
                            to: 1.25
                        }
                        NumberAnimation {
                            duration: 260
                            easing.type: Easing.OutBack
                            property: "scale"
                            target: badge
                            to: 1.0
                        }
                    }
                }
                Connections {
                    function onPhaseChanged() {
                        if (dialog.phase === "connected")
                            popIn.restart();
                    }

                    target: dialog
                }
            }
            // What is going on.
            Text {
                color: dialog.phase === "connected" ? "#ffffff" : (dialog.phase === "failed" ? "#e0a040" : "#e0e0e6")
                font.pixelSize: Math.round(dialog.f * 1.1)
                font.weight: Font.DemiBold
                horizontalAlignment: Text.AlignHCenter
                text: dialog.isServer
                    ? (dialog.phase === "connected" ? "Connected with " + dialog.sync.sessionPhone : "Waiting for phone …")
                    : (dialog.phase === "connected" ? "Connected with " + (dialog.sync.pcName || "PC")
                       : dialog.phase === "failed" ? "PC not found"
                       : "Searching for " + (dialog.sync.pcName || "PC") + " …")
                width: parent.width
                wrapMode: Text.Wrap
            }
            Hint {
                text: dialog.isServer
                    ? (dialog.phase === "connected"
                       ? (dialog.sync.sessionSyncing ? "Syncing …" : dialog.sync.sessionResult)
                       : (dialog.sync.serverRunning ? "Tap “Connect to PC” on your phone" : (dialog.sync.serverError || "Sync does not start")))
                    : (dialog.phase === "failed"
                       ? "Click “Connect phone” on the PC. Both in the same WLAN."
                       : dialog.phase === "connected" ? dialog.sync.status : "")
                visible: text !== ""
            }

            // Phone: playlist changes that are not on the PC yet.
            Hint {
                text: dialog.player.changesText
                visible: !dialog.isServer && text !== ""
            }

            // Phone: what came with the last sync.
            Rectangle {
                color: "#1c1c22"
                height: syncInfo.height + Math.round(dialog.u * 1.4)
                radius: Math.round(dialog.u * 0.7)
                visible: !dialog.isServer && dialog.phase === "connected" && dialog.sync.trackCount > 0
                width: parent.width

                Column {
                    id: syncInfo

                    anchors.centerIn: parent
                    spacing: Math.round(dialog.u * 0.2)
                    width: parent.width - Math.round(dialog.u * 1.6)

                    Text {
                        color: "#ffffff"
                        font.pixelSize: Math.round(dialog.f * 0.92)
                        font.weight: Font.DemiBold
                        text: dialog.sync.trackCount + " tracks  ·  " + dialog.sync.playlistCount + " playlists"
                    }
                    Text {
                        color: "#c8c8d0"
                        font.pixelSize: Math.round(dialog.f * 0.82)
                        text: dialog.sync.matchedCount + " found on this device  ·  " + dialog.sync.ambiguousCount + " ambiguous  ·  " + dialog.sync.missingCount + " missing"
                        width: parent.width
                        wrapMode: Text.Wrap
                    }
                    Text {
                        color: "#9a9aa3"
                        font.pixelSize: Math.round(dialog.f * 0.78)
                        text: "Last sync " + dialog.sync.lastSync
                        visible: dialog.sync.lastSync !== ""
                    }
                }
            }
            // Phone: stars / comments / texts changed here and on the PC differently: which one
            // stays (the other is replaced with the next sync).
            Rectangle {
                id: conflictBox

                readonly property var items: Mixxx.TrackNotes.revision >= 0 ? Mixxx.TrackNotes.conflicts() : []

                // Cues ([[kind, in, out, comment, colour], ...]): the pads, with the time where
                // the other side has none or another one there.
                function cuesShown(value, other) {
                    const mine = value ? JSON.parse(value) : [];
                    const theirs = other ? JSON.parse(other) : [];
                    const pads = mine.filter(c => c[0] > 0).map(c => {
                        const s = c[1] / 1000;
                        const same = theirs.some(o => o[0] === c[0] && Math.abs(o[1] - c[1]) <= 2);
                        const time = Math.floor(s / 60) + ":" + (s % 60 < 10 ? "0" : "") + (s % 60).toFixed(1);
                        return "ABC DEFGHIJ".charAt(c[0] - 1) + (same ? "" : " " + time);
                    });
                    const memory = mine.filter(c => c[0] === 0).length;
                    const parts = [];
                    if (pads.length > 0)
                        parts.push("hot cue " + pads.join(", "));
                    if (memory > 0)
                        parts.push(memory + " memory");
                    return parts.length > 0 ? parts.join(" + ") : "no cues";
                }
                function shown(field, value, other) {
                    if (field === "cues")
                        return cuesShown(value, other);
                    if (field === "rating")
                        return value > 0 ? value + " ★" : "no stars";
                    const text = String(value === undefined || value === null ? "" : value);
                    return text === "" ? "(empty)" : "“" + text + "”";
                }

                border.color: "#e0a040"
                border.width: 1
                color: "#1c1c22"
                height: conflictColumn.height + Math.round(dialog.u * 1.4)
                radius: Math.round(dialog.u * 0.7)
                visible: !dialog.isServer && items.length > 0
                width: parent.width

                Column {
                    id: conflictColumn

                    anchors.centerIn: parent
                    spacing: Math.round(dialog.u * 0.6)
                    width: parent.width - Math.round(dialog.u * 1.6)

                    Text {
                        color: "#e0a040"
                        font.pixelSize: Math.round(dialog.f * 0.92)
                        font.weight: Font.DemiBold
                        text: conflictBox.items.length === 1 ? "1 value changed here and on the PC" : conflictBox.items.length + " values changed here and on the PC"
                        width: parent.width
                        wrapMode: Text.Wrap
                    }
                    Repeater {
                        model: conflictBox.items

                        Column {
                            id: conflictRow

                            required property var modelData

                            spacing: Math.round(dialog.u * 0.3)
                            width: conflictColumn.width

                            Text {
                                color: "#ffffff"
                                elide: Text.ElideRight
                                font.pixelSize: Math.round(dialog.f * 0.85)
                                text: (conflictRow.modelData.title || conflictRow.modelData.key) + (conflictRow.modelData.artist ? " – " + conflictRow.modelData.artist : "") + "  ·  " + conflictRow.modelData.field
                                width: parent.width
                            }
                            Row {
                                spacing: Math.round(dialog.u * 0.5)
                                width: parent.width

                                WideButton {
                                    height: Math.round(dialog.u * (lines > 1 ? 4.4 : 2.4))
                                    lines: conflictRow.modelData.field === "cues" ? 3 : 1
                                    text: "Phone: " + conflictBox.shown(conflictRow.modelData.field, conflictRow.modelData.phone, conflictRow.modelData.pc)
                                    width: (parent.width - parent.spacing) / 2
                                    onClicked: Mixxx.TrackNotes.resolveConflict(conflictRow.modelData.key, conflictRow.modelData.field, true)
                                }
                                WideButton {
                                    height: Math.round(dialog.u * (lines > 1 ? 4.4 : 2.4))
                                    lines: conflictRow.modelData.field === "cues" ? 3 : 1
                                    text: "PC: " + conflictBox.shown(conflictRow.modelData.field, conflictRow.modelData.pc, conflictRow.modelData.phone)
                                    width: (parent.width - parent.spacing) / 2
                                    onClicked: Mixxx.TrackNotes.resolveConflict(conflictRow.modelData.key, conflictRow.modelData.field, false)
                                }
                            }
                        }
                    }
                    Text {
                        color: "#9a9aa3"
                        font.pixelSize: Math.round(dialog.f * 0.78)
                        text: "“Phone” goes to the PC and rekordbox with the next sync."
                        width: parent.width
                        wrapMode: Text.Wrap
                    }
                }
            }
            // Phone: changes not yet on the PC.
            Hint {
                text: Mixxx.TrackNotes.pendingCount === 1 ? "1 track with stars / comments / cues to send" : Mixxx.TrackNotes.pendingCount + " tracks with stars / comments / cues to send"
                visible: !dialog.isServer && dialog.phase === "connected" && Mixxx.TrackNotes.pendingCount > 0
            }
            // Computer: what the phone gets.
            Text {
                color: "#e05050"
                font.pixelSize: Math.round(dialog.f * 0.8)
                horizontalAlignment: Text.AlignHCenter
                // Only when something is wrong with the rekordbox collection.
                text: dialog.xmlInfo.ok ? "" : (dialog.xmlInfo.error || "")
                visible: dialog.isServer && text !== ""
                width: parent.width
                wrapMode: Text.Wrap
            }

            WideButton {
                active: dialog.isServer ? !dialog.sync.sessionSyncing : !dialog.sync.busy
                main: true
                text: (dialog.isServer ? dialog.sync.sessionSyncing : dialog.sync.busy) ? "Syncing …" : "Sync now"
                visible: dialog.phase === "connected"
                onClicked: dialog.isServer ? dialog.sync.requestSync() : dialog.sync.sync()
            }
            WideButton {
                main: true
                text: "Try again"
                visible: !dialog.isServer && dialog.phase === "failed"
                onClicked: dialog.sync.connectToPc()
            }

            // Computer: the paired phones (small) and a new pairing.
            Column {
                spacing: Math.round(dialog.u * 0.3)
                visible: dialog.isServer && dialog.showPhones && dialog.sync.pairedDevices.length > 0
                width: parent.width

                Repeater {
                    model: dialog.sync.pairedDevices

                    Item {
                        required property var modelData
                        readonly property bool here: dialog.sync.connectedDevices.indexOf(modelData.name) >= 0

                        height: Math.round(dialog.u * 2.0)
                        width: parent.width

                        Rectangle {
                            id: phoneDot

                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            color: parent.here ? dialog.good : "#4a4a55"
                            height: Math.round(dialog.u * 0.45)
                            radius: height / 2
                            width: height
                        }
                        Text {
                            anchors.left: phoneDot.right
                            anchors.leftMargin: Math.round(dialog.u * 0.5)
                            anchors.right: removeLink.left
                            anchors.verticalCenter: parent.verticalCenter
                            color: "#d4d4dc"
                            elide: Text.ElideRight
                            font.pixelSize: Math.round(dialog.f * 0.85)
                            text: modelData.name || "Phone"
                        }
                        LinkText {
                            id: removeLink

                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            danger: true
                            text: "Remove"
                            onClicked: dialog.sync.removeDevice(modelData.id)
                        }
                    }
                }
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Math.round(dialog.u * 1.6)

                LinkText {
                    text: (dialog.showPhones ? "Hide phones" : "Paired phones") + " (" + dialog.sync.pairedDevices.length + ")"
                    visible: dialog.isServer && dialog.sync.pairedDevices.length > 0
                    onClicked: dialog.showPhones = !dialog.showPhones
                }
                LinkText {
                    text: dialog.isServer ? "Pair new phone" : "Unpair"
                    danger: !dialog.isServer
                    onClicked: {
                        if (dialog.isServer) {
                            dialog.pairingPage = true;
                            dialog.sync.newPairingCode();
                            dialog.secondsLeft = dialog.sync.pairingSecondsLeft();
                        } else {
                            dialog.sync.unpair();
                            dialog.startPhonePairing();
                        }
                    }
                }
            }
        }

        // ================= computer: pair a new phone (once per phone) =================
        Column {
            spacing: Math.round(dialog.u * 0.9)
            visible: dialog.isServer && dialog.pairingPage
            width: parent.width

            Hint {
                text: "Once per phone. On the phone: tap ⇄ (Connect to PC), then enter this code."
            }
            Rectangle {
                color: "#1c1c22"
                height: codeColumn.height + Math.round(dialog.u * 1.6)
                radius: Math.round(dialog.u * 0.7)
                width: parent.width

                Column {
                    id: codeColumn

                    anchors.centerIn: parent
                    spacing: Math.round(dialog.u * 0.3)
                    width: parent.width - Math.round(dialog.u * 1.6)

                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        color: "#ffffff"
                        font.letterSpacing: Math.round(dialog.u * 0.5)
                        font.pixelSize: Math.round(dialog.f * 2.6)
                        font.weight: Font.Bold
                        text: dialog.secondsLeft > 0 ? dialog.sync.pairingCode.substring(0, 3) + " " + dialog.sync.pairingCode.substring(3) : "– – –"
                    }
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        color: "#9a9aa3"
                        font.pixelSize: Math.round(dialog.f * 0.8)
                        text: dialog.secondsLeft > 0 ? "valid for " + Math.floor(dialog.secondsLeft / 60) + ":" + String(dialog.secondsLeft % 60).padStart(2, "0") : "The code ran out"
                    }
                }
            }
            WideButton {
                active: dialog.sync.serverRunning
                main: dialog.secondsLeft <= 0
                text: "New code"
                onClicked: {
                    dialog.sync.newPairingCode();
                    dialog.secondsLeft = dialog.sync.pairingSecondsLeft();
                }
            }
            LinkText {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "Back"
                visible: dialog.sync.pairedDevices.length > 0
                onClicked: dialog.pairingPage = false
            }
        }

        // ================= phone, not paired: pair once =================
        Column {
            spacing: Math.round(dialog.u * 0.8)
            visible: !dialog.isServer && !dialog.sync.paired
            width: parent.width

            Hint {
                text: "Only once. On the PC in FLXXX3: ⇄ (Connect phone) > Pair new phone. PC and phone in the same WLAN."
            }
            // Found computers (the first one is chosen).
            Repeater {
                model: dialog.manualAddress ? [] : dialog.sync.foundComputers

                Rectangle {
                    required property var modelData
                    readonly property bool chosen: dialog.chosenHost === modelData.host

                    border.color: chosen ? dialog.accent : "transparent"
                    border.width: 2
                    color: pcArea.pressed ? "#2e2e36" : "#1c1c22"
                    height: Math.round(dialog.u * 3.2)
                    radius: Math.round(dialog.u * 0.7)
                    width: parent.width

                    DJ.PlayerIcon {
                        id: pcIcon

                        anchors.left: parent.left
                        anchors.leftMargin: Math.round(dialog.u * 0.9)
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#ffffff"
                        height: Math.round(dialog.u * 1.4)
                        name: "pc"
                        width: height
                    }
                    Column {
                        anchors.left: pcIcon.right
                        anchors.leftMargin: Math.round(dialog.u * 0.7)
                        anchors.verticalCenter: parent.verticalCenter

                        Text {
                            color: "#ffffff"
                            font.pixelSize: Math.round(dialog.f * 0.95)
                            font.weight: Font.DemiBold
                            text: modelData.name
                        }
                        Text {
                            color: "#9a9aa3"
                            font.pixelSize: Math.round(dialog.f * 0.75)
                            text: modelData.host
                        }
                    }
                    MouseArea {
                        id: pcArea

                        anchors.fill: parent
                        onClicked: {
                            dialog.chosenHost = modelData.host;
                            codeField.forceActiveFocus();
                        }
                    }
                }
            }
            Hint {
                text: dialog.sync.searching ? "Searching PCs in WLAN …" : "No PC found. Is FLXXX3 open on the PC?"
                visible: !dialog.manualAddress && dialog.sync.foundComputers.length === 0
            }
            Field {
                id: hostField

                inputMethodHints: Qt.ImhPreferNumbers | Qt.ImhNoPredictiveText
                placeholderText: "IP address of the PC"
                visible: dialog.manualAddress || (!dialog.sync.searching && dialog.sync.foundComputers.length === 0)
                width: parent.width
            }
            Field {
                id: codeField

                font.letterSpacing: Math.round(dialog.u * 0.3)
                horizontalAlignment: TextInput.AlignHCenter
                inputMethodHints: Qt.ImhDigitsOnly
                maximumLength: 6
                placeholderText: "Code from the PC"
                width: parent.width

                onAccepted: dialog.tryPair()
            }
            WideButton {
                active: !dialog.sync.busy && dialog.host() !== "" && codeField.text.length === 6
                main: true
                text: dialog.sync.busy ? "Pairing …" : "Pair"
                onClicked: dialog.tryPair()
            }
            Hint {
                color: dialog.sync.busy ? dialog.accent : "#e0a040"
                text: dialog.sync.status
                visible: text !== ""
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Math.round(dialog.u * 1.4)

                LinkText {
                    opacity: dialog.sync.searching ? 0.4 : 1
                    text: "Search again"
                    onClicked: {
                        if (dialog.sync.searching)
                            return;
                        dialog.manualAddress = false;
                        dialog.chosenHost = "";
                        dialog.sync.discover();
                    }
                }
                LinkText {
                    text: "Enter address"
                    visible: !dialog.manualAddress && dialog.sync.foundComputers.length > 0
                    onClicked: {
                        dialog.manualAddress = true;
                        hostField.forceActiveFocus();
                    }
                }
            }
        }
    }
}
