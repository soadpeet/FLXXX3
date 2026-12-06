import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode: settings of the music player (⋮ > Utility).
// - which infos of a track are shown, in the library and on the song screen (or the same in both)
// - which texts can be changed right on the song screen (at most 3)
// - Automix (the function comes later) and the matching keys
// - the rows of the former menu: source, sync, music folders, rescan, DJ mode, quit.
// Every change is saved at once (Mixxx.Config android settings).
Popup {
    id: dialog

    // The PlayerView (colours, units, settings).
    required property var player
    // Computer: smaller, all options on one screen (two columns).
    readonly property real u: player.u * (player.desktop ? 0.72 : 1)
    readonly property real f: player.f * (player.desktop ? 0.78 : 1)

    function toggle(list, id) {
        const i = list.indexOf(id);
        return i >= 0 ? list.filter(x => x !== id) : list.concat([id]);
    }

    // A row with a name and one or two check boxes.
    component CheckBox: Rectangle {
        id: box

        property bool checked: false
        property bool active: true
        signal clicked

        border.color: checked ? dialog.player.accent : "#5a5a66"
        border.width: Math.max(1, Math.round(dialog.u * 0.12))
        color: checked ? dialog.player.accent : "transparent"
        height: Math.round(dialog.u * 1.7)
        opacity: active ? 1 : 0.3
        radius: Math.round(dialog.u * 0.35)
        width: height

        Text {
            anchors.centerIn: parent
            color: "#000000"
            font.pixelSize: Math.round(dialog.f * 0.95)
            font.weight: Font.Bold
            text: "✓"
            visible: box.checked
        }
        MouseArea {
            anchors.fill: parent
            anchors.margins: -Math.round(dialog.u * 0.6)
            enabled: box.active
            onClicked: box.clicked()
        }
    }
    component Switch: Rectangle {
        id: sw

        property bool checked: false
        signal clicked

        color: checked ? dialog.player.accent : "#3a3a44"
        height: Math.round(dialog.u * 1.6)
        radius: height / 2
        width: Math.round(dialog.u * 2.9)

        Rectangle {
            color: "#ffffff"
            height: parent.height - Math.round(dialog.u * 0.4)
            radius: height / 2
            width: height
            x: sw.checked ? parent.width - width - Math.round(dialog.u * 0.2) : Math.round(dialog.u * 0.2)
            y: Math.round(dialog.u * 0.2)

            Behavior on x {
                NumberAnimation {
                    duration: 120
                }
            }
        }
        MouseArea {
            anchors.fill: parent
            anchors.margins: -Math.round(dialog.u * 0.5)
            onClicked: sw.clicked()
        }
    }
    // A row that opens something (source, sync, folders ...).
    component ActionRow: Item {
        id: arow

        property alias text: arowText.text
        property alias hint: arowHint.text
        property string action: ""
        property bool danger: false

        height: Math.max(Math.round(dialog.u * 3.0), arowColumn.height + Math.round(dialog.u * 0.8))
        width: parent ? parent.width : 0

        Rectangle {
            anchors.fill: parent
            anchors.leftMargin: -Math.round(dialog.u * 0.6)
            anchors.rightMargin: -Math.round(dialog.u * 0.6)
            color: arowArea.pressed ? "#1e1e25" : "transparent"
            radius: Math.round(dialog.u * 0.4)
        }
        Column {
            id: arowColumn

            anchors.left: parent.left
            anchors.right: arowChevron.left
            anchors.rightMargin: Math.round(dialog.u * 0.8)
            anchors.verticalCenter: parent.verticalCenter
            spacing: Math.round(dialog.u * 0.15)

            Text {
                id: arowText

                color: arow.danger ? "#ff8a95" : "#ececf1"
                font.pixelSize: Math.round(dialog.f * 0.92)
                width: parent.width
                wrapMode: Text.Wrap
            }
            Text {
                id: arowHint

                color: "#8a8a96"
                elide: Text.ElideRight
                font.pixelSize: Math.round(dialog.f * 0.72)
                visible: text !== ""
                width: parent.width
            }
        }
        Text {
            id: arowChevron

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            color: "#6a6a76"
            font.pixelSize: Math.round(dialog.f * 1.2)
            text: "›"
        }
        MouseArea {
            id: arowArea

            anchors.fill: parent
            onClicked: dialog.player.menuAction(arow.action)
        }
    }
    // A row with a name and a choice of DJ / Player / last used (start mode).
    component StartRow: Item {
        id: srow

        property alias text: srowText.text
        property string settingKey: ""
        property string fallback: "last"
        property string value: Mixxx.Config.androidSetting(settingKey, fallback)

        height: Math.round(dialog.u * 5.2)
        width: parent ? parent.width : 0

        Text {
            id: srowText

            anchors.left: parent.left
            anchors.top: parent.top
            anchors.topMargin: Math.round(dialog.u * 0.3)
            color: "#ececf1"
            font.pixelSize: Math.round(dialog.f * 0.92)
        }
        Row {
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Math.round(dialog.u * 0.4)
            anchors.left: parent.left
            spacing: Math.round(dialog.u * 0.4)

            Repeater {
                model: [{ id: "dj", t: "DJ" }, { id: "player", t: "Player" }, { id: "last", t: "Last used" }]

                Rectangle {
                    id: choice

                    required property var modelData
                    readonly property bool on: srow.value === modelData.id

                    border.color: on ? dialog.player.accent : "#3a3a44"
                    border.width: 1
                    color: on ? Qt.rgba(dialog.player.accent.r, dialog.player.accent.g, dialog.player.accent.b, 0.18) : (choiceArea.pressed ? "#1e1e25" : "transparent")
                    height: Math.round(dialog.u * 2.2)
                    radius: height / 2
                    width: choiceText.implicitWidth + Math.round(dialog.u * 1.6)

                    Text {
                        id: choiceText

                        anchors.centerIn: parent
                        color: choice.on ? "#ffffff" : "#b4b4be"
                        font.pixelSize: Math.round(dialog.f * 0.8)
                        font.weight: choice.on ? Font.DemiBold : Font.Normal
                        text: choice.modelData.t
                    }
                    MouseArea {
                        id: choiceArea

                        anchors.fill: parent
                        onClicked: {
                            srow.value = choice.modelData.id;
                            Mixxx.Config.setAndroidSetting(srow.settingKey, srow.value);
                        }
                    }
                }
            }
        }
    }
    component SectionTitle: Text {
        color: dialog.player.accent
        font.capitalization: Font.AllUppercase
        font.letterSpacing: 1
        font.pixelSize: Math.round(dialog.f * 0.72)
        font.weight: Font.DemiBold
        topPadding: Math.round(dialog.u * 1.2)
    }
    component SwitchRow: Item {
        id: row

        property alias text: rowText.text
        property alias hint: rowHint.text
        property bool checked: false
        signal clicked

        height: Math.max(Math.round(dialog.u * 3.0), rowColumn.height + Math.round(dialog.u * 0.8))
        width: parent ? parent.width : 0

        Column {
            id: rowColumn

            anchors.left: parent.left
            anchors.right: rowSwitch.left
            anchors.rightMargin: Math.round(dialog.u * 0.8)
            anchors.verticalCenter: parent.verticalCenter
            spacing: Math.round(dialog.u * 0.15)

            Text {
                id: rowText

                color: "#ececf1"
                font.pixelSize: Math.round(dialog.f * 0.92)
                width: parent.width
                wrapMode: Text.Wrap
            }
            Text {
                id: rowHint

                color: "#8a8a96"
                font.pixelSize: Math.round(dialog.f * 0.72)
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
            }
        }
        Switch {
            id: rowSwitch

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            checked: row.checked
            onClicked: row.clicked()
        }
    }

    background: Rectangle {
        color: dialog.player.bg
    }
    closePolicy: Popup.CloseOnEscape
    height: parent ? parent.height : 0
    modal: true
    padding: 0
    parent: Overlay.overlay
    width: parent ? parent.width : 0

    // ---- header ----
    Item {
        id: head

        height: Math.round(dialog.u * 3.6)

        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            topMargin: dialog.player.topInset
        }
        DJ.PlayerIcon {
            id: backIcon

            color: "#ffffff"
            height: Math.round(dialog.u * 1.5)
            name: "back"
            width: height

            anchors {
                left: parent.left
                leftMargin: Math.round(dialog.u * 1.0)
                verticalCenter: parent.verticalCenter
            }
            MouseArea {
                anchors.fill: parent
                anchors.margins: -Math.round(dialog.u * 0.8)
                onClicked: dialog.close()
            }
        }
        Text {
            anchors.left: backIcon.right
            anchors.leftMargin: Math.round(dialog.u * 0.8)
            anchors.verticalCenter: parent.verticalCenter
            color: "#ffffff"
            font.pixelSize: Math.round(dialog.f * 1.3)
            font.weight: Font.Bold
            text: "Utility"
        }
    }

    Flickable {
        id: flick

        bottomMargin: Math.round(dialog.u * 2) + dialog.player.navInset
        clip: true
        contentHeight: content.height
        contentWidth: width

        anchors {
            bottom: parent.bottom
            left: parent.left
            right: parent.right
            top: head.bottom
        }
        Flow {
            id: content

            // Computer: two columns side by side; phone: one below the other.
            readonly property real gap: Math.round(dialog.u * 3)
            readonly property real colWidth: dialog.player.desktop ? Math.floor((width - gap) / 2) : width

            spacing: dialog.player.desktop ? gap : Math.round(dialog.u * 0.2)
            x: Math.round(dialog.u * 1.4)
            width: flick.width - Math.round(dialog.u * 2.8)

            Column {
                spacing: Math.round(dialog.u * 0.2)
                width: content.colWidth

                // ---- mode: DJ view, music player, preparation (comes later) ----
                SectionTitle {
                    text: "Mode"
                }
                Row {
                    id: modeRow

                    readonly property real tileWidth: (width - 2 * spacing) / 3

                    spacing: Math.round(dialog.u * 0.7)
                    width: parent.width

                    Repeater {
                        model: [
                            { id: "dj", t: "DJ", icon: "◉◉" },
                            { id: "player", t: "Player", icon: "♫" },
                            { id: "prep", t: "Prepare", icon: "☰" }]

                        Rectangle {
                            id: modeTile

                            required property var modelData
                            readonly property bool active: modelData.id === "player"
                            readonly property bool available: modelData.id !== "prep"

                            border.color: active ? dialog.player.accent : "#2a2a32"
                            border.width: active ? Math.max(2, Math.round(dialog.u * 0.15)) : 1
                            color: active ? Qt.rgba(dialog.player.accent.r, dialog.player.accent.g, dialog.player.accent.b, 0.16)
                                 : modeArea.pressed ? "#1e1e25" : "#111115"
                            height: Math.round(dialog.u * 5.4)
                            opacity: available ? 1 : 0.45
                            radius: Math.round(dialog.u * 0.7)
                            width: modeRow.tileWidth

                            Column {
                                anchors.centerIn: parent
                                spacing: Math.round(dialog.u * 0.2)

                                Text {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    color: modeTile.active ? dialog.player.accent : "#d4d4dc"
                                    font.pixelSize: Math.round(dialog.f * 1.5)
                                    text: modeTile.modelData.icon
                                }
                                Text {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    color: modeTile.active ? "#ffffff" : "#b4b4be"
                                    font.pixelSize: Math.round(dialog.f * 0.78)
                                    font.weight: modeTile.active ? Font.DemiBold : Font.Normal
                                    text: modeTile.modelData.t
                                }
                                Text {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    color: "#8a8a96"
                                    font.pixelSize: Math.round(dialog.f * 0.6)
                                    text: "coming soon"
                                    visible: !modeTile.available
                                }
                            }
                            MouseArea {
                                id: modeArea

                                anchors.fill: parent
                                enabled: modeTile.available && !modeTile.active
                                onClicked: dialog.player.menuAction(modeTile.modelData.id)
                            }
                        }
                    }
                }

                // ---- start: which mode, with and without a DJ controller (MainWindow.qml) ----
                SectionTitle {
                    text: "Start"
                }
                StartRow {
                    fallback: "dj"
                    settingKey: "start_mode_mixer"
                    text: "With DJ mixer connected"
                }
                StartRow {
                    fallback: "last"
                    settingKey: "start_mode_nomixer"
                    text: "Without DJ mixer"
                }
            }
            Column {
                spacing: Math.round(dialog.u * 0.2)
                width: content.colWidth

                // ---- library ----
                SectionTitle {
                    text: "Library"
                }
                ActionRow {
                    action: "source"
                    hint: dialog.player.sourceName() || "No source"
                    text: "Choose source"
                }
                ActionRow {
                    action: "folders"
                    hint: "Add or remove folders"
                    text: "Music folders"
                }
                ActionRow {
                    action: "rescan"
                    hint: "New, changed and moved files"
                    text: Mixxx.Library.libraryScanActive ? "Scanning …" : "Rescan"
                }

                // ---- infos shown ----
                SectionTitle {
                    visible: !dialog.player.desktop
                    text: "Shown info"
                }
                SwitchRow {
                    visible: !dialog.player.desktop
                    checked: dialog.player.showSame
                    hint: "Otherwise set separately for library and song view"
                    text: "Same for library and song view"
                    onClicked: {
                        dialog.player.showSame = !dialog.player.showSame;
                        dialog.player.saveSettings();
                    }
                }
                // Column titles
                Item {
                    visible: !dialog.player.desktop
                    height: Math.round(dialog.u * 2.0)
                    width: parent.width

                    Row {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Math.round(dialog.u * 0.6)

                        Repeater {
                            model: dialog.player.showSame ? ["Show"] : ["Library", "Song"]

                            Text {
                                required property string modelData

                                color: "#8a8a96"
                                font.pixelSize: Math.round(dialog.f * 0.7)
                                horizontalAlignment: Text.AlignHCenter
                                text: modelData
                                width: Math.round(dialog.u * 4.6)
                            }
                        }
                    }
                }
                Repeater {
                    model: dialog.player.desktop ? [] : dialog.player.infoFields

                    Item {
                        id: infoRow

                        required property var modelData

                        height: Math.round(dialog.u * 2.8)
                        width: parent.width

                        Rectangle {
                            anchors.bottom: parent.bottom
                            color: "#1c1c22"
                            height: 1
                            width: parent.width
                        }
                        Text {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            color: "#ececf1"
                            font.pixelSize: Math.round(dialog.f * 0.92)
                            text: infoRow.modelData.t
                        }
                        Row {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: Math.round(dialog.u * 0.6)

                            // Library (or both when the same)
                            Item {
                                height: Math.round(dialog.u * 2.0)
                                width: Math.round(dialog.u * 4.6)

                                CheckBox {
                                    anchors.centerIn: parent
                                    checked: dialog.player.showLib.indexOf(infoRow.modelData.id) >= 0
                                    onClicked: {
                                        dialog.player.showLib = dialog.toggle(dialog.player.showLib, infoRow.modelData.id);
                                        dialog.player.saveSettings();
                                    }
                                }
                            }
                            // Song screen
                            Item {
                                height: Math.round(dialog.u * 2.0)
                                visible: !dialog.player.showSame
                                width: Math.round(dialog.u * 4.6)

                                CheckBox {
                                    anchors.centerIn: parent
                                    checked: dialog.player.showSongOwn.indexOf(infoRow.modelData.id) >= 0
                                    onClicked: {
                                        dialog.player.showSongOwn = dialog.toggle(dialog.player.showSongOwn, infoRow.modelData.id);
                                        dialog.player.saveSettings();
                                    }
                                }
                            }
                        }
                    }
                }

                // ---- quick fields ----
                SectionTitle {
                    visible: !dialog.player.desktop
                    text: "Quick edit in song view (max. 3)"
                }
                Repeater {
                    model: dialog.player.desktop ? [] : dialog.player.editFields

                    Item {
                        id: quickRow

                        required property var modelData
                        readonly property bool on: dialog.player.quickFields.indexOf(modelData.id) >= 0

                        height: Math.round(dialog.u * 2.8)
                        width: parent.width

                        Rectangle {
                            anchors.bottom: parent.bottom
                            color: "#1c1c22"
                            height: 1
                            width: parent.width
                        }
                        Text {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            color: "#ececf1"
                            font.pixelSize: Math.round(dialog.f * 0.92)
                            text: quickRow.modelData.t
                        }
                        CheckBox {
                            active: quickRow.on || dialog.player.quickFields.length < 3
                            anchors.right: parent.right
                            anchors.rightMargin: Math.round(dialog.u * 1.45)
                            anchors.verticalCenter: parent.verticalCenter
                            checked: quickRow.on
                            onClicked: {
                                dialog.player.quickFields = dialog.toggle(dialog.player.quickFields, quickRow.modelData.id);
                                dialog.player.saveSettings();
                            }
                        }
                    }
                }

                // ---- playback ----
                SectionTitle {
                    text: "Playback"
                }
                SwitchRow {
                    checked: dialog.player.automix
                    hint: "Transitions between tracks (coming soon)"
                    text: "Automix"
                    onClicked: {
                        dialog.player.automix = !dialog.player.automix;
                        dialog.player.saveSettings();
                    }
                }
                SwitchRow {
                    checked: dialog.player.showKeys
                    hint: "Highlights keys in the library that match the playing track (Camelot). The key must be shown in the library."
                    text: "Show matching keys"
                    onClicked: {
                        dialog.player.showKeys = !dialog.player.showKeys;
                        dialog.player.saveSettings();
                    }
                }

                // ---- window (computer only) ----
                SectionTitle {
                    text: "Window"
                    visible: dialog.player.desktop
                }
                // The set also to a second playback device (virtual audio cable for OBS).
                ActionRow {
                    readonly property string streamState: Mixxx.StreamOutput.status

                    action: "streamOutput"
                    hint: Mixxx.StreamOutput.device === "" ? "Off – for OBS: send the sound to a virtual audio cable"
                        : Mixxx.StreamOutput.device + (streamState === "running" ? "  ·  on" : (streamState !== "" && streamState !== "starting" ? "  ·  " + streamState : ""))
                    text: "Stream output (OBS)"
                    visible: dialog.player.desktop && Mixxx.StreamOutput.available
                }
                // Transparency of the window: a thin bar like the volume in the player bar.
                Item {
                    height: Math.round(dialog.u * 3.0)
                    visible: dialog.player.desktop
                    width: parent ? parent.width : 0

                    readonly property real amount: 1 - dialog.player.windowOpacity
                    readonly property real maxAmount: 1.0

                    Text {
                        id: opacityTitle

                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#ececf1"
                        font.pixelSize: Math.round(dialog.f * 0.92)
                        text: "Transparency"
                    }
                    Text {
                        id: opacityValue

                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#a6a6b0"
                        font.pixelSize: Math.round(dialog.f * 0.85)
                        horizontalAlignment: Text.AlignRight
                        text: Math.round(parent.amount * 100) + " %"
                        width: Math.round(dialog.u * 3.2)
                    }
                    Item {
                        id: opacityBar

                        anchors.right: opacityValue.left
                        anchors.rightMargin: Math.round(dialog.u * 0.8)
                        anchors.verticalCenter: parent.verticalCenter
                        height: Math.round(dialog.u * 1.4)
                        width: Math.round(dialog.u * 14)

                        readonly property real share: Math.max(0, Math.min(1, parent.amount / parent.maxAmount))

                        function setFrom(x) {
                            const share = Math.max(0, Math.min(1, x / width));
                            const amount = Math.round(share * parent.maxAmount * 20) / 20;
                            dialog.player.setWindowOpacity(1 - amount);
                        }

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            color: Qt.rgba(1, 1, 1, 0.14)
                            height: opacityHover.hovered ? 5 : 3
                            radius: height / 2
                            width: parent.width

                            Rectangle {
                                color: dialog.player.accent
                                height: parent.height
                                radius: height / 2
                                width: parent.width * opacityBar.share
                            }
                        }
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            color: "#ffffff"
                            height: Math.round(dialog.u * 0.8)
                            radius: height / 2
                            width: height
                            x: parent.width * opacityBar.share - width / 2
                        }
                        HoverHandler {
                            id: opacityHover

                            cursorShape: Qt.PointingHandCursor
                        }
                        MouseArea {
                            anchors.fill: parent
                            preventStealing: true

                            onPositionChanged: mouse => {
                                if (pressed)
                                    opacityBar.setFrom(mouse.x);
                            }
                            onPressed: mouse => opacityBar.setFrom(mouse.x)
                            onWheel: wheel => dialog.player.setWindowOpacity(dialog.player.windowOpacity + (wheel.angleDelta.y > 0 ? -0.05 : 0.05))
                        }
                    }
                }
            }
        }
    }
}
