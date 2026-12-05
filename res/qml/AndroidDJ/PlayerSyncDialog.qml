import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode: WLAN SYNC between FLXXX3 on the computer and on the phone.
// Computer: switch the sync on, show the pairing code, see and remove the paired phones.
// Phone, not paired: the computer is found in the home network (or its address is typed),
// then the code it shows is entered. Phone, paired: fetch the Rekordbox collection again and
// see how many tracks were found on this device.
Popup {
    id: dialog

    // The PlayerView (colours, units, device name).
    required property var player
    readonly property real u: player.u
    readonly property real f: player.f
    readonly property var sync: Mixxx.PcSync
    // The computer is the server: it shows the code, the phone enters it.
    readonly property bool isServer: sync.serverAvailable
    property var xmlInfo: ({})
    property int secondsLeft: 0
    readonly property bool codeShown: isServer && sync.serverRunning && secondsLeft > 0 && sync.pairingCode !== ""
    // Phone: the address field only when no computer was found or the user wants to type it.
    property bool manualAddress: false
    property string chosenHost: ""

    // A wide button (MouseArea: the tap must not reach the list below the dialog).
    component WideButton: Rectangle {
        id: wide

        property bool main: false
        property bool active: true
        property alias text: wideText.text
        signal clicked

        color: main ? (wideArea.pressed ? Qt.darker(dialog.player.accent, 1.2) : dialog.player.accent) : (wideArea.pressed ? "#3a3a44" : "#2e2e37")
        height: Math.round(dialog.u * 2.8)
        opacity: active ? 1 : 0.4
        radius: height / 2
        width: parent ? parent.width : 100

        Text {
            id: wideText

            anchors.centerIn: parent
            color: wide.main ? "#111111" : "#ffffff"
            font.pixelSize: Math.round(dialog.f * 0.95)
            font.weight: Font.DemiBold
        }
        MouseArea {
            id: wideArea

            anchors.fill: parent
            enabled: wide.active
            onClicked: wide.clicked()
        }
    }
    component Field: TextField {
        id: field

        color: "#ffffff"
        font.pixelSize: Math.round(dialog.f * 1.0)
        placeholderTextColor: "#6a6a73"

        background: Rectangle {
            border.color: field.activeFocus ? dialog.player.accent : "#3a3a44"
            border.width: 1
            color: "#15151a"
            implicitHeight: Math.round(dialog.u * 2.8)
            radius: Math.round(dialog.u * 0.5)
        }
    }
    component Hint: Text {
        color: "#9a9aa3"
        font.pixelSize: Math.round(dialog.f * 0.85)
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

    modal: true
    padding: Math.round(u * 1.4)
    parent: Overlay.overlay
    width: Math.min(parent ? parent.width - 2 * u : 600, u * 26)
    x: parent ? Math.round((parent.width - width) / 2) : 0
    // At the top: the keyboard of the system fits below.
    y: Math.round(u * 3)

    background: Rectangle {
        color: "#22222a"
        radius: Math.round(dialog.u * 1.0)

        // Taps on free space of the dialog stay in the dialog.
        MouseArea {
            acceptedButtons: Qt.AllButtons
            anchors.fill: parent
        }
    }
    Overlay.modal: Rectangle {
        color: "#b0000000"
    }

    // The phone talks to the computer only while this page is open.
    onClosed: Mixxx.PcSync.setWatching(false)
    onOpened: {
        Mixxx.PcSync.setWatching(true);
        codeField.text = "";
        if (dialog.isServer) {
            dialog.xmlInfo = dialog.sync.checkXml();
            dialog.secondsLeft = dialog.sync.pairingSecondsLeft();
        } else if (!dialog.sync.paired) {
            dialog.manualAddress = false;
            dialog.chosenHost = "";
            if (hostField.text === "")
                hostField.text = dialog.sync.pcHost;
            dialog.sync.discover();
        }
    }

    Timer {
        interval: 1000
        repeat: true
        running: dialog.opened && dialog.isServer
        onTriggered: dialog.secondsLeft = dialog.sync.pairingSecondsLeft()
    }
    // Phone: the first computer that answers is chosen.
    Connections {
        function onClientChanged() {
            const found = dialog.sync.foundComputers;
            if (dialog.chosenHost === "" && found.length > 0)
                dialog.chosenHost = found[0].host;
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
                text: dialog.isServer ? "Connect phone" : (dialog.sync.paired ? dialog.sync.pcName : "Connect to PC")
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

        // ================= computer =================
        Column {
            spacing: Math.round(dialog.u * 0.9)
            visible: dialog.isServer
            width: parent.width

            // State: switch, name and address.
            Rectangle {
                color: "#2a2a33"
                height: Math.round(dialog.u * 3.6)
                radius: Math.round(dialog.u * 0.7)
                width: parent.width

                Rectangle {
                    id: stateDot

                    anchors.left: parent.left
                    anchors.leftMargin: Math.round(dialog.u * 0.9)
                    anchors.verticalCenter: parent.verticalCenter
                    color: dialog.sync.serverRunning ? "#33d17a" : (dialog.sync.serverEnabled ? "#e05050" : "#6a6a73")
                    height: Math.round(dialog.u * 0.6)
                    radius: height / 2
                    width: height
                }
                Column {
                    anchors.left: stateDot.right
                    anchors.leftMargin: Math.round(dialog.u * 0.7)
                    anchors.right: syncSwitch.left
                    anchors.rightMargin: Math.round(dialog.u * 0.5)
                    anchors.verticalCenter: parent.verticalCenter

                    Text {
                        color: "#ffffff"
                        font.pixelSize: Math.round(dialog.f * 0.95)
                        font.weight: Font.DemiBold
                        text: dialog.sync.serverRunning ? "Sync on" : (dialog.sync.serverEnabled ? "Sync does not start" : "Sync off")
                    }
                    Text {
                        color: "#9a9aa3"
                        elide: Text.ElideRight
                        font.pixelSize: Math.round(dialog.f * 0.8)
                        text: dialog.sync.serverRunning ? dialog.sync.computerName + "  ·  " + dialog.sync.addresses.join(", ") : (dialog.sync.serverEnabled ? dialog.sync.serverError : "No phone can reach this PC")
                        width: parent.width
                    }
                }
                // On / off switch.
                Rectangle {
                    id: syncSwitch

                    anchors.right: parent.right
                    anchors.rightMargin: Math.round(dialog.u * 0.9)
                    anchors.verticalCenter: parent.verticalCenter
                    color: dialog.sync.serverEnabled ? dialog.player.accent : "#4a4a55"
                    height: Math.round(dialog.u * 1.5)
                    radius: height / 2
                    width: Math.round(dialog.u * 2.8)

                    Rectangle {
                        color: "#ffffff"
                        height: parent.height - 6
                        radius: height / 2
                        width: height
                        x: dialog.sync.serverEnabled ? parent.width - width - 3 : 3
                        y: 3

                        Behavior on x {
                            NumberAnimation {
                                duration: 120
                            }
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -Math.round(dialog.u * 0.5)
                        onClicked: dialog.sync.serverEnabled = !dialog.sync.serverEnabled
                    }
                }
            }
            // Phones connected now (they say hello every 30 seconds).
            Text {
                color: dialog.sync.connectedDevices.length > 0 ? "#33d17a" : "#9a9aa3"
                font.pixelSize: Math.round(dialog.f * 0.9)
                text: dialog.sync.connectedDevices.length > 0 ? "● Connected: " + dialog.sync.connectedDevices.join(", ") : "No phone connected right now"
                visible: dialog.sync.serverRunning && dialog.sync.pairedDevices.length > 0
                width: parent.width
                wrapMode: Text.Wrap
            }
            // What the phone gets.
            Column {
                spacing: Math.round(dialog.u * 0.15)
                width: parent.width

                Text {
                    color: dialog.xmlInfo.ok ? "#e0e0e6" : "#e05050"
                    font.pixelSize: Math.round(dialog.f * 0.9)
                    text: dialog.xmlInfo.ok ? "rekordbox.xml:  " + dialog.xmlInfo.tracks + " tracks,  " + dialog.xmlInfo.playlists + " Playlists" : (dialog.xmlInfo.error || "")
                    width: parent.width
                    wrapMode: Text.Wrap
                }
                Text {
                    color: "#6a6a73"
                    elide: Text.ElideMiddle
                    font.pixelSize: Math.round(dialog.f * 0.75)
                    text: dialog.sync.xmlPath
                    width: parent.width
                }
            }
            // The code: valid for 5 minutes and for one phone.
            Rectangle {
                color: "#15151a"
                height: codeColumn.height + Math.round(dialog.u * 1.6)
                radius: Math.round(dialog.u * 0.7)
                visible: dialog.codeShown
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
                        text: dialog.sync.pairingCode.substring(0, 3) + " " + dialog.sync.pairingCode.substring(3)
                    }
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        color: "#9a9aa3"
                        font.pixelSize: Math.round(dialog.f * 0.8)
                        horizontalAlignment: Text.AlignHCenter
                        text: "On the phone: Player > ⋮ > Connect to PC\nvalid for " + Math.floor(dialog.secondsLeft / 60) + ":" + String(dialog.secondsLeft % 60).padStart(2, "0")
                        width: parent.width
                        wrapMode: Text.Wrap
                    }
                }
            }
            WideButton {
                active: dialog.sync.serverRunning
                main: true
                text: dialog.codeShown ? "New code" : "Show code"
                onClicked: {
                    dialog.sync.newPairingCode();
                    dialog.secondsLeft = dialog.sync.pairingSecondsLeft();
                }
            }
            // Paired phones.
            Text {
                color: "#9a9aa3"
                font.pixelSize: Math.round(dialog.f * 0.8)
                text: "PAIRED PHONES"
                visible: dialog.sync.pairedDevices.length > 0
            }
            Repeater {
                model: dialog.sync.pairedDevices

                Rectangle {
                    required property var modelData

                    color: "#2a2a33"
                    height: Math.round(dialog.u * 3.2)
                    radius: Math.round(dialog.u * 0.7)
                    width: parent.width

                    Column {
                        anchors.left: parent.left
                        anchors.leftMargin: Math.round(dialog.u * 0.9)
                        anchors.right: removeText.left
                        anchors.verticalCenter: parent.verticalCenter

                        Text {
                            color: "#ffffff"
                            elide: Text.ElideRight
                            font.pixelSize: Math.round(dialog.f * 0.9)
                            text: modelData.name || "Phone"
                            width: parent.width
                        }
                        Text {
                            color: "#9a9aa3"
                            font.pixelSize: Math.round(dialog.f * 0.75)
                            text: modelData.lastSeen ? "last seen " + String(modelData.lastSeen).replace("T", " ").substring(0, 16) : "not synced yet"
                        }
                    }
                    Text {
                        id: removeText

                        anchors.right: parent.right
                        anchors.rightMargin: Math.round(dialog.u * 0.9)
                        anchors.verticalCenter: parent.verticalCenter
                        color: removeArea.pressed ? "#ff8080" : "#e05050"
                        font.pixelSize: Math.round(dialog.f * 0.85)
                        text: "Remove"

                        MouseArea {
                            id: removeArea

                            anchors.fill: parent
                            anchors.margins: -Math.round(dialog.u * 0.5)
                            onClicked: dialog.sync.removeDevice(modelData.id)
                        }
                    }
                }
            }
        }

        // ================= phone, not paired =================
        Column {
            spacing: Math.round(dialog.u * 0.8)
            visible: !dialog.isServer && !dialog.sync.paired
            width: parent.width

            Hint {
                text: "On the PC in FLXXX3: ⋮ > Connect phone > Show code. PC and phone in the same WLAN."
            }
            // Found computers (the first one is chosen).
            Repeater {
                model: dialog.manualAddress ? [] : dialog.sync.foundComputers

                Rectangle {
                    required property var modelData
                    readonly property bool chosen: dialog.chosenHost === modelData.host

                    border.color: chosen ? dialog.player.accent : "transparent"
                    border.width: 2
                    color: pcArea.pressed ? "#3a3a44" : "#2a2a33"
                    height: Math.round(dialog.u * 3.2)
                    radius: Math.round(dialog.u * 0.7)
                    width: parent.width

                    Column {
                        anchors.left: parent.left
                        anchors.leftMargin: Math.round(dialog.u * 0.9)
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
                text: dialog.sync.searching ? "Searching PCs in WLAN …" : "No PC found. Is sync on at the PC?"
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
                text: "Pair"
                onClicked: dialog.tryPair()
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Math.round(dialog.u * 1.4)

                Text {
                    color: searchArea.pressed ? "#ffffff" : "#c8c8d0"
                    font.pixelSize: Math.round(dialog.f * 0.85)
                    opacity: dialog.sync.searching ? 0.4 : 1
                    text: "Search again"

                    MouseArea {
                        id: searchArea

                        anchors.fill: parent
                        anchors.margins: -Math.round(dialog.u * 0.5)
                        enabled: !dialog.sync.searching
                        onClicked: {
                            dialog.manualAddress = false;
                            dialog.chosenHost = "";
                            dialog.sync.discover();
                        }
                    }
                }
                Text {
                    color: manualArea.pressed ? "#ffffff" : "#c8c8d0"
                    font.pixelSize: Math.round(dialog.f * 0.85)
                    text: "Enter address"
                    visible: !dialog.manualAddress && dialog.sync.foundComputers.length > 0

                    MouseArea {
                        id: manualArea

                        anchors.fill: parent
                        anchors.margins: -Math.round(dialog.u * 0.5)
                        onClicked: {
                            dialog.manualAddress = true;
                            hostField.forceActiveFocus();
                        }
                    }
                }
            }
        }

        // ================= phone, paired =================
        Column {
            spacing: Math.round(dialog.u * 0.9)
            visible: !dialog.isServer && dialog.sync.paired
            width: parent.width

            Rectangle {
                color: "#2a2a33"
                height: pairedInfo.height + Math.round(dialog.u * 1.6)
                radius: Math.round(dialog.u * 0.7)
                width: parent.width

                Column {
                    id: pairedInfo

                    anchors.left: parent.left
                    anchors.leftMargin: Math.round(dialog.u * 0.9)
                    anchors.right: parent.right
                    anchors.rightMargin: Math.round(dialog.u * 0.9)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Math.round(dialog.u * 0.25)

                    Text {
                        color: "#ffffff"
                        font.pixelSize: Math.round(dialog.f * 0.95)
                        font.weight: Font.DemiBold
                        text: dialog.sync.trackCount > 0 ? dialog.sync.trackCount + " tracks  ·  " + dialog.sync.playlistCount + " Playlists" : "Nothing fetched yet"
                    }
                    Text {
                        color: "#c8c8d0"
                        font.pixelSize: Math.round(dialog.f * 0.85)
                        text: dialog.sync.matchedCount + " found on this device\n" + dialog.sync.ambiguousCount + " ambiguous  ·  " + dialog.sync.missingCount + " not on this device"
                        visible: dialog.sync.trackCount > 0
                        width: parent.width
                        wrapMode: Text.Wrap
                    }
                    Text {
                        color: "#9a9aa3"
                        font.pixelSize: Math.round(dialog.f * 0.8)
                        text: (dialog.sync.lastSync !== "" ? "Last " + dialog.sync.lastSync + "  ·  " : "") + dialog.sync.pcHost
                    }
                    Text {
                        color: dialog.sync.pcOnline ? "#33d17a" : "#e0a040"
                        font.pixelSize: Math.round(dialog.f * 0.85)
                        text: dialog.sync.pcOnline ? "● Connected to the PC" : "● PC not reachable right now (FLXXX3 or sync off on the PC?)"
                        width: parent.width
                        wrapMode: Text.Wrap
                    }
                }
            }
            WideButton {
                active: !dialog.sync.busy
                main: true
                text: dialog.sync.busy ? "Syncing …" : "Sync now"
                onClicked: dialog.sync.sync()
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: unpairArea.pressed ? "#ff8080" : "#e05050"
                font.pixelSize: Math.round(dialog.f * 0.85)
                text: "Unpair"

                MouseArea {
                    id: unpairArea

                    anchors.fill: parent
                    anchors.margins: -Math.round(dialog.u * 0.5)
                    onClicked: dialog.sync.unpair()
                }
            }
        }

        // ---- status of the last action (phone) ----
        Text {
            color: dialog.sync.busy ? dialog.player.accent : "#e0e0e6"
            font.pixelSize: Math.round(dialog.f * 0.9)
            horizontalAlignment: Text.AlignHCenter
            text: dialog.sync.status
            visible: !dialog.isServer && text !== ""
            width: parent.width
            wrapMode: Text.Wrap
        }
    }
}
