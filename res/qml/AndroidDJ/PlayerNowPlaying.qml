import "../" as Skin
import Mixxx 1.0 as Mixxx
import QtQuick
import QtQuick.Controls
import "." as DJ

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode: NOW PLAYING. Big cover, title, stars, the waveform of the track as seek bar,
// PREVIOUS / PLAY / NEXT with SHUFFLE and REPEAT, and the comment. Swiping down (or the arrow)
// goes back to the library. Upright the parts are stacked, on a wide screen the cover is left.
Rectangle {
    id: root

    // The PlayerView (state, colours, playback).
    required property var player
    readonly property real u: player.u
    readonly property real f: player.f
    readonly property bool wide: width > height * 1.1
    readonly property var info: player.current || ({})

    // The keyboard was closed (Android BACK): editing ends and the comment is saved.
    Connections {
        function onVisibleChanged() {
            if (!Qt.inputMethod.visible && root.editing && root.touchKeyboard)
                keyboardGone.restart();
        }

        target: Qt.inputMethod
    }
    // Short delay: the keyboard is hidden for a moment while it changes its layout.
    Timer {
        id: keyboardGone

        interval: 250
        onTriggered: {
            // Marked text: Android can take the keyboard away for its cut and copy window, the
            // editing goes on (a tap elsewhere saves).
            if (!Qt.inputMethod.visible && !(root.editItem && root.editItem.selectedText.length > 0))
                root.finishComment(true);
        }
    }
    // Leaving the screen saves the comment.
    Connections {
        function onNowPlayingOpenChanged() {
            if (!root.player.nowPlayingOpen && root.editing)
                root.finishComment(true);
            if (!root.player.nowPlayingOpen)
                root.closeInfo();
        }

        target: root.player
    }
    // The screen follows the finger when swiping down.
    readonly property bool dragging: swipe.active
    readonly property real dragOffset: swipe.active ? Math.max(0, swipe.lastY) : 0
    // Comment editing happens right in the comment field. While editing, the cover, stars,
    // waveform and buttons step aside and the field moves up under the title, so the keyboard
    // never covers what is typed. Hiding the keyboard (Android BACK), ENTER or a tap elsewhere
    // saves. `editTrack`: the track the comment belongs to.
    property var editTrack: null
    property bool editing: false
    // Phone: while editing, the field moves up under the title (the keyboard). Computer: all
    // fields stay where they are.
    readonly property bool layoutEditing: editing && !player.desktop
    // Quick sketch of the waveform of the current track (until the real one is there).
    property var sketchLevels: []
    property string sketchUrl: ""
    readonly property string currentUrl: root.player.current ? String(root.player.current.url || "") : ""
    onCurrentUrlChanged: {
        root.sketchLevels = [];
        root.sketchUrl = root.currentUrl;
        if (root.currentUrl !== "")
            Mixxx.TrackNotes.sketch(root.currentUrl, 200);
    }
    onSketchLevelsChanged: {
        sketchCanvas.requestPaint();
        playedCanvas.requestPaint();
    }

    Connections {
        function onSketchReady(url, levels) {
            if (url === root.sketchUrl)
                root.sketchLevels = levels;
        }

        target: Mixxx.TrackNotes
    }
    // Phones and tablets type with the screen keyboard (closing it ends the editing).
    readonly property bool touchKeyboard: Qt.platform.os === "android" || Qt.platform.os === "ios"

    // The field being edited ("comment", "genre", "title", "artist", "album") and its text item.
    property string editName: ""
    property var editItem: null
    function startEdit(name, item) {
        // Computer: a click on another field saves the one being edited.
        if (root.editing)
            root.finishComment(true);
        root.editTrack = root.player.current;
        if (!root.editTrack)
            return;
        // First editing (the Binding of the field lets go of the text), then the text.
        root.editName = name;
        root.editItem = item;
        root.editing = true;
        item.text = root.player.fieldOf(root.editTrack, name);
        item.cursorPosition = item.length;
        item.forceActiveFocus();
        Qt.inputMethod.show();
    }
    function finishComment(save) {
        if (!root.editing)
            return;
        Qt.inputMethod.commit();
        const item = root.editItem;
        const name = root.editName;
        const text = item ? item.text.trim() : "";
        root.editing = false;
        root.editName = "";
        root.editItem = null;
        if (item)
            item.focus = false;
        Qt.inputMethod.hide();
        root.forceActiveFocus();
        const track = root.editTrack;
        root.editTrack = null;
        if (save && track && item)
            root.saveField(track, name, text);
    }
    function saveField(track, name, text) {
        if (text === root.player.fieldOf(track, name))
            return;
        if (name !== "comment") {
            Mixxx.TrackNotes.setField(track, name, text);
            return;
        }
        // The comment goes to its own track, also when the track changed while editing.
        Mixxx.TrackNotes.setComment(track, text);
    }
    // ---- the info page: all infos of the track ----
    property bool infoOpen: false
    property var infoTrack: null
    function openInfo() {
        if (root.editing)
            root.finishComment(true);
        root.infoTrack = root.player.current;
        if (root.infoTrack)
            root.infoOpen = true;
    }
    // Saves what was changed (also when the page is left with BACK or swiping).
    function closeInfo() {
        if (!root.infoTrack)
            return;
        Qt.inputMethod.commit();
        const track = root.infoTrack;
        for (let i = 0; i < infoRepeater.count; ++i) {
            const item = infoRepeater.itemAt(i);
            if (track && item)
                root.saveField(track, item.fieldId, item.editText.trim());
        }
        Qt.inputMethod.hide();
        root.infoTrack = null;
        root.infoOpen = false;
    }
    onInfoOpenChanged: {
        if (!root.infoOpen && root.infoTrack)
            root.closeInfo();
    }
    function shows(id) {
        return root.player.showSong.indexOf(id) >= 0;
    }
    function fieldName(id) {
        const f = root.player.editFields.find(x => x.id === id);
        return f ? f.t : id;
    }

    color: player.desktop ? "transparent" : player.bg

    Mixxx.ControlProxy { id: positionProxy; group: root.player.activeGroup; key: "playposition" }
    Mixxx.ControlProxy { id: durationProxy; group: root.player.activeGroup; key: "duration" }
    Mixxx.ControlProxy { id: bpmProxy; group: root.player.activeGroup; key: "file_bpm" }
    Mixxx.ControlProxy { id: loadedProxy; group: root.player.activeGroup; key: "track_loaded" }

    // Nothing below reacts to touches (the swipe below still works).
    MouseArea {
        acceptedButtons: Qt.AllButtons
        anchors.fill: parent

        onWheel: wheel => wheel.accepted = true
        onPressed: {
            if (root.editing)
                root.finishComment(true);
        }
    }
    // Swipe down: back to the library.
    DragHandler {
        id: swipe

        // The way down so far. The translation of the handler is already 0 when it ends.
        property real lastY: 0

        onActiveTranslationChanged: {
            if (active)
                lastY = activeTranslation.y;
        }

        // Computer: closed with the bar or ESC, not by dragging.
        enabled: !root.player.desktop
        target: null
        xAxis.enabled: false

        onActiveChanged: {
            if (active)
                lastY = 0;
            else if (lastY > root.u * 2.5)
                root.player.nowPlayingOpen = false;
        }
    }

    // The orange glow behind everything (phone). Computer: the see-through background of the
    // window is already behind it (a second one would cover the desktop).
    Loader {
        active: !root.player.desktop
        anchors.fill: parent
        source: "PlayerGlow.qml"

        onLoaded: item.player = root.player
    }

    // ---- top: back to the library ----
    Item {
        id: top

        height: Math.round(root.u * 3.6)

        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            topMargin: root.player.topInset
        }

        // Grip: shows that the screen can be swiped down.
        Rectangle {
            visible: !root.player.desktop
            color: "#55ffffff"
            height: Math.max(3, Math.round(root.u * 0.18))
            radius: height / 2
            width: Math.round(root.u * 2.6)

            anchors {
                horizontalCenter: parent.horizontalCenter
                top: parent.top
                topMargin: Math.round(root.u * 0.35)
            }
        }
        Rectangle {
            id: libraryButton

            color: libraryTap.pressed ? "#33ffffff" : "#1fffffff"
            height: Math.round(root.u * 2.3)
            radius: height / 2
            width: libraryRow.width + Math.round(root.u * 1.4)

            anchors {
                left: parent.left
                leftMargin: Math.round(root.u * 0.7)
                verticalCenter: parent.verticalCenter
                verticalCenterOffset: Math.round(root.u * 0.2)
            }
            Row {
                id: libraryRow

                anchors.centerIn: parent
                spacing: Math.round(root.u * 0.35)

                DJ.PlayerIcon {
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#ffffff"
                    height: Math.round(root.u * 1.2)
                    name: "down"
                    width: height
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#ffffff"
                    font.pixelSize: Math.round(root.f * 0.85)
                    font.weight: Font.DemiBold
                    text: "Library"
                }
            }
            TapHandler {
                id: libraryTap

                margin: Math.round(root.u * 0.6)
                onTapped: root.player.nowPlayingOpen = false
            }
        }
        Text {
            id: queueText

            color: "#c8c8d0"
            font.pixelSize: Math.round(root.f * 0.8)
            text: root.player.queue.length > 0 ? (root.player.queueIndex + 1) + " / " + root.player.queue.length : ""

            anchors {
                right: infoButton.left
                rightMargin: Math.round(root.u * 0.9)
                verticalCenter: libraryButton.verticalCenter
            }
        }
        // Phone: UTILITY, at the same place and size as in the library.
        DJ.PlayerIcon {
            id: utilityButton

            color: root.player.textMain
            height: Math.round(root.u * 2.1)
            name: "more"
            visible: !root.player.desktop
            width: height

            anchors {
                right: parent.right
                rightMargin: Math.round(root.u * 0.8)
                verticalCenter: libraryButton.verticalCenter
            }
            TapHandler {
                margin: Math.round(root.u * 0.5)
                onTapped: {
                    // A text being typed is saved first.
                    if (root.editing)
                        root.finishComment(true);
                    root.player.openUtility();
                }
            }
        }
        // All infos of the track: see and change them.
        Rectangle {
            id: infoButton

            color: infoTap.pressed ? "#33ffffff" : "#1fffffff"
            height: Math.round(root.u * 2.3)
            radius: height / 2
            visible: !!root.player.current
            width: infoText.implicitWidth + Math.round(root.u * 1.6)

            anchors {
                right: utilityButton.visible ? utilityButton.left : parent.right
                rightMargin: Math.round(root.u * (utilityButton.visible ? 1.0 : 0.7))
                verticalCenter: libraryButton.verticalCenter
            }
            Text {
                id: infoText

                anchors.centerIn: parent
                color: "#ffffff"
                font.pixelSize: Math.round(root.f * 0.85)
                font.weight: Font.DemiBold
                text: "Infos"
            }
            TapHandler {
                id: infoTap

                margin: Math.round(root.u * 0.4)
                onTapped: root.openInfo()
            }
        }
    }

    // ---- cover: big, with title and artist in it ----
    Rectangle {
        id: cover

        readonly property bool hasImage: coverImage.status === Image.Ready
        readonly property real size: root.wide
                ? Math.min(root.height - top.y - top.height - 2 * root.u, root.width * 0.42)
                : Math.max(root.u * 8, Math.min(root.width - 0.8 * root.u,
                    root.height - top.y - top.height - panel.height - controls.height - root.player.navInset - 4 * root.u))

        // A light frame.
        border.color: "#2c2c34"
        border.width: Math.max(1, Math.round(root.u * 0.08))
        clip: true
        color: Qt.rgba(0, 0, 0, 0.3)
        height: size
        visible: !root.layoutEditing
        radius: Math.round(root.u * 0.8)
        width: size
        x: root.wide ? Math.round(root.u * 2) : Math.round((root.width - size) / 2)
        y: top.y + top.height + (root.wide ? Math.round((root.height - top.y - top.height - size) / 2) - root.u : Math.round(root.u * 0.2))

        // Without a cover: the FLXXX3 sign on the dark background.
        Row {
            anchors.centerIn: parent
            anchors.verticalCenterOffset: -Math.round(cover.size * 0.1)
            opacity: 0.35
            visible: !cover.hasImage

            Repeater {
                model: [{ t: "FL", c: "#ffffff" }, { t: "XXX", c: root.player.accent }, { t: "3", c: "#ffffff" }]

                Text {
                    required property var modelData

                    color: modelData.c
                    font.bold: true
                    font.letterSpacing: Math.round(cover.size * 0.012)
                    font.pixelSize: Math.round(cover.size * 0.15)
                    text: modelData.t
                }
            }
        }
        Image {
            id: coverImage

            anchors.fill: parent
            asynchronous: true
            fillMode: Image.PreserveAspectCrop
            source: root.info.cover || ""
            sourceSize: Qt.size(600, 600)
        }
        // The light frame also over a cover picture.
        Rectangle {
            anchors.fill: parent
            border.color: cover.border.color
            border.width: cover.border.width
            color: "transparent"
            radius: cover.radius
            z: 2
        }
        // Title and artist at the bottom of the picture, on a dark shade.
        Rectangle {
            anchors.bottom: parent.bottom
            height: titleColumn.height + Math.round(root.u * 2.2)
            width: parent.width

            gradient: Gradient {
                GradientStop { color: "#00000000"; position: 0.0 }
                GradientStop { color: cover.hasImage ? "#d9000000" : "#00000000"; position: 0.55 }
            }
        }
        // Key and BPM at the bottom right of the picture.
        Column {
            id: keyBpmColumn

            readonly property string keyText: root.shows("key") ? root.player.keyShownOf(root.info) : ""
            readonly property real bpm: bpmProxy.value > 0 ? bpmProxy.value : (root.info.bpm || 0)

            spacing: Math.round(root.u * 0.1)
            visible: keyText !== "" || (root.shows("bpm") && bpm > 0)

            anchors {
                bottom: parent.bottom
                bottomMargin: Math.round(root.u * 1.0)
                right: parent.right
                rightMargin: Math.round(root.u * 1.1)
            }
            Text {
                anchors.right: parent.right
                color: "#ffffff"
                font.pixelSize: Math.round(root.f * 1.3)
                font.weight: Font.Bold
                text: keyBpmColumn.keyText
                visible: text !== ""
            }
            Text {
                anchors.right: parent.right
                color: "#d4d4dc"
                font.pixelSize: Math.round(root.f * 0.92)
                text: Math.round(keyBpmColumn.bpm) + " BPM"
                visible: root.shows("bpm") && keyBpmColumn.bpm > 0
            }
        }
        Column {
            id: titleColumn

            spacing: Math.round(root.u * 0.15)

            anchors {
                bottom: parent.bottom
                bottomMargin: Math.round(root.u * 1.0)
                left: parent.left
                leftMargin: Math.round(root.u * 1.1)
                right: keyBpmColumn.visible ? keyBpmColumn.left : parent.right
                rightMargin: Math.round(root.u * 1.1)
            }
            // What is shown follows the settings (⋮ > Utility).
            Text {
                color: "#ffffff"
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 1.3)
                font.weight: Font.Bold
                maximumLineCount: 2
                text: Mixxx.TrackNotes.revision >= 0 && root.shows("title") ? root.player.fieldOf(root.info, "title") : ""
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
            }
            Text {
                color: "#d4d4dc"
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.92)
                text: Mixxx.TrackNotes.revision >= 0 && root.shows("artist") ? root.player.fieldOf(root.info, "artist") : ""
                visible: text !== ""
                width: parent.width
            }
            Text {
                color: "#b4b4be"
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.78)
                text: {
                    Mixxx.TrackNotes.revision;
                    const parts = [];
                    for (const id of ["album", "genre"]) {
                        const v = root.shows(id) ? root.player.fieldOf(root.info, id) : "";
                        if (v !== "")
                            parts.push(v);
                    }
                    return parts.join("  ·  ");
                }
                visible: text !== ""
                width: parent.width
            }
            Text {
                color: "#9a9aa6"
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.75)
                text: {
                    const parts = [];
                    if (root.shows("duration") && durationProxy.value > 0)
                        parts.push(root.player.timeText(durationProxy.value));
                    return parts.join("  ·  ");
                }
                visible: text !== ""
                width: parent.width
            }
        }
    }

    // ---- everything below (upright) or right of the cover (wide) ----
    Column {
        id: panel

        spacing: Math.round(root.u * (root.player.desktop ? 0.6 : (root.wide ? 0.9 : 0.75)))
        // More room between the stars and the waveform.
        readonly property real gap: Math.round(root.u * (root.player.desktop ? 0.3 : 1.2))
        width: root.wide && !root.layoutEditing ? root.width - cover.width - 6 * root.u : root.width - 3 * root.u
        x: root.wide && !root.layoutEditing ? cover.x + cover.width + 2 * root.u : Math.round(1.5 * root.u)
        y: root.layoutEditing ? top.y + top.height + Math.round(root.u * 0.6)
                : root.wide ? top.y + top.height + Math.round(root.u * 1.0) : cover.y + cover.height + Math.round(root.u * 1.2)

        // While editing the comment the picture is away: the title stays in view.
        Text {
            color: "#ffffff"
            elide: Text.ElideRight
            font.pixelSize: Math.round(root.f * 1.1)
            font.weight: Font.Bold
            text: root.player.fieldOf(root.info, "title")
            visible: root.layoutEditing
            width: parent.width
        }
        // Stars: a tap sets them, a tap on the current number removes them. Sliding over
        // them sets the number under the finger when it is lifted.
        Row {
            id: starRow

            visible: !root.layoutEditing && root.shows("rating")

            // While sliding: the number under the finger, otherwise -1.
            property int dragRating: -1
            readonly property int shown: dragRating >= 0 ? dragRating : root.player.rating

            function ratingAt(x) {
                return Math.max(0, Math.min(5, Math.ceil(x / (width / 5))));
            }

            // Centred upright, left on a wide screen (an anchor set back to undefined kept
            // the old place).
            spacing: Math.round(root.u * 0.3)
            x: root.wide ? 0 : Math.round((panel.width - width) / 2)

            DragHandler {
                id: starSlide

                grabPermissions: PointerHandler.CanTakeOverFromAnything
                target: null
                yAxis.enabled: false

                onActiveChanged: {
                    if (active) {
                        starRow.dragRating = starRow.ratingAt(centroid.position.x);
                    } else {
                        root.player.setRatingTo(starRow.dragRating);
                        starRow.dragRating = -1;
                    }
                }
                onCentroidChanged: {
                    if (active)
                        starRow.dragRating = starRow.ratingAt(centroid.position.x);
                }
            }

            Repeater {
                model: 5

                Item {
                    required property int index

                    height: Math.round(root.u * (root.player.desktop ? 1.8 : 2.4))
                    width: height

                    Text {
                        anchors.centerIn: parent
                        color: parent.index < starRow.shown ? root.player.accent : Qt.rgba(1, 1, 1, 0.18)
                        font.pixelSize: Math.round(Math.min(root.f * 2.0, parent.height * 0.85))
                        text: "★"
                    }
                    TapHandler {
                        onTapped: root.player.setRating(parent.index + 1)
                    }
                }
            }
        }
        Item {
            height: panel.gap
            visible: !root.layoutEditing
            width: 1
        }
        // Waveform as seek bar: tap or drag jumps there.
        Column {
            visible: !root.layoutEditing
            spacing: Math.round(root.u * 0.25)
            width: parent.width

            Item {
                height: Math.round(root.u * (root.player.desktop ? 2.0 : 2.6))
                width: parent.width

                // The waveform: a quick sketch of the track, there at once (the full analysis
                // takes seconds). Played part in the colour of the track.
                Canvas {
                    id: sketchCanvas

                    property color barColor: "#a4a4b0"

                    anchors.fill: parent
                    visible: root.sketchLevels.length > 0

                    onPaint: {
                        const ctx = getContext("2d");
                        ctx.reset();
                        const levels = root.sketchLevels;
                        const n = levels.length;
                        if (n === 0)
                            return;
                        ctx.fillStyle = barColor;
                        const w = width / n;
                        for (let i = 0; i < n; ++i) {
                            const h = Math.max(2, levels[i] * height);
                            ctx.fillRect(i * w, height - h, Math.max(1, w * 0.7), h);
                        }
                    }
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                }
                // The played part: the same bars, darker.
                Item {
                    clip: true
                    height: parent.height
                    visible: sketchCanvas.visible
                    width: Math.round(parent.width * Math.max(0, Math.min(1, positionProxy.value)))

                    Canvas {
                        id: playedCanvas

                        height: sketchCanvas.height
                        width: sketchCanvas.width

                        onPaint: {
                            const ctx = getContext("2d");
                            ctx.reset();
                            const levels = root.sketchLevels;
                            const n = levels.length;
                            if (n === 0)
                                return;
                            ctx.fillStyle = "#4a4a54";
                            const w = width / n;
                            for (let i = 0; i < n; ++i) {
                                const h = Math.max(2, levels[i] * height);
                                ctx.fillRect(i * w, height - h, Math.max(1, w * 0.7), h);
                            }
                        }
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                    }
                }
                MouseArea {
                    function seek(x) {
                        positionProxy.value = Math.max(0, Math.min(1, x / width));
                    }

                    anchors.fill: parent
                    preventStealing: true

                    onPositionChanged: mouse => seek(mouse.x)
                    onPressed: mouse => seek(mouse.x)
                }
            }
            Item {
                height: timeLeft.implicitHeight
                width: parent.width

                Text {
                    id: timeLeft

                    color: "#c8c8d0"
                    font.pixelSize: Math.round(root.f * 0.75)
                    text: root.player.timeText(positionProxy.value * durationProxy.value)
                }
                Text {
                    anchors.right: parent.right
                    color: "#c8c8d0"
                    font.pixelSize: Math.round(root.f * 0.75)
                    text: root.player.timeText(durationProxy.value)
                }
            }
        }
        // The comment when it is shown but not changed here (settings).
        Text {
            color: "#a6a6b0"
            font.pixelSize: Math.round(root.f * 0.85)
            maximumLineCount: 3
            elide: Text.ElideRight
            text: root.player.fieldOf(root.info, "comment")
            visible: !root.editing && !root.player.desktop && root.shows("comment") && root.player.quickFields.indexOf("comment") < 0 && text !== ""
            width: parent.width
            wrapMode: Text.Wrap
        }
        // Quick fields (settings, at most 3): a tap starts editing right here.
        Flow {
            id: quickFlow

            spacing: panel.spacing
            width: parent.width

            Repeater {
                // Computer: every field of the track can be changed right here.
                model: root.player.desktop ? ["title", "artist", "album", "genre", "comment"] : root.player.quickFields

                Rectangle {
                    id: card

                    required property int index
                    required property string modelData
                    // Phone: two fields side by side, in one line (with three the last one has the
                    // whole width, and so has the one being changed: the others are away then).
                    readonly property bool half: !root.player.desktop && !active
                        && (index % 2 === 1 || index + 1 < root.player.quickFields.length)
                    readonly property bool active: root.editing && root.editName === modelData
                    readonly property bool cut: half && field.length > 0

                    border.color: active ? root.player.accent : "transparent"
                    border.width: 1
                    color: active ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(1, 1, 1, 0.07)
                    clip: root.player.desktop || half
                    height: Math.max(Math.round(root.u * (root.player.desktop ? 2.6 : 3.2)), cardColumn.height + Math.round(root.u * (root.player.desktop ? 0.6 : 0.9)))
                    radius: Math.round(root.u * 0.6)
                    visible: !root.layoutEditing || active
                    // Computer: two fields side by side, the comment over the whole width.
                    width: half || (root.player.desktop && modelData !== "comment") ? Math.floor((parent.width - parent.spacing) / 2) : parent.width

                    DJ.PlayerIcon {
                        id: editIcon

                        color: root.player.accent
                        height: Math.round(root.u * 1.1)
                        name: "edit"
                        visible: !card.half
                        width: card.half ? 0 : height

                        anchors {
                            left: parent.left
                            leftMargin: Math.round(root.u * (card.half ? 0.2 : 0.8))
                            verticalCenter: parent.verticalCenter
                        }
                    }
                    Column {
                        id: cardColumn

                        anchors {
                            left: editIcon.right
                            leftMargin: Math.round(root.u * 0.7)
                            right: clearButton.visible ? clearButton.left : syncDot.left
                            rightMargin: Math.round(root.u * 0.5)
                            verticalCenter: parent.verticalCenter
                        }
                        Text {
                            color: "#8a8a96"
                            font.pixelSize: Math.round(root.f * 0.62)
                            text: root.fieldName(card.modelData)
                            visible: root.player.desktop || root.player.quickFields.length > 1 || card.modelData !== "comment"
                        }
                        TextArea {
                            id: field

                            background: null
                            bottomPadding: 0
                            color: "#ffffff"
                            font.pixelSize: Math.round(root.f * 0.9)
                            inputMethodHints: Qt.ImhNoPredictiveText
                            leftPadding: 0
                            // Side by side: the line below is shown (cut with "…").
                            opacity: card.cut ? 0 : 1
                            height: card.cut ? cutText.height : implicitHeight
                            placeholderText: "Add " + root.fieldName(card.modelData).toLowerCase()
                            placeholderTextColor: "#7a7a86"
                            readOnly: !card.active
                            rightPadding: 0
                            topPadding: Math.round(root.u * 0.1)
                            width: parent.width
                            // Computer: one line, only the comment wraps.
                            wrapMode: root.player.desktop && card.modelData !== "comment" ? TextEdit.NoWrap : TextEdit.Wrap

                            Keys.onReturnPressed: event => {
                                if (event.modifiers & Qt.ShiftModifier) {
                                    event.accepted = false;
                                    return;
                                }
                                root.finishComment(true);
                            }
                            Keys.onEnterPressed: root.finishComment(true)

                            Text {
                                id: cutText

                                color: "#ffffff"
                                elide: Text.ElideRight
                                font.pixelSize: field.font.pixelSize
                                maximumLineCount: 1
                                parent: cardColumn.parent
                                text: field.text.replace(/\s*\n\s*/g, " ")
                                topPadding: field.topPadding
                                visible: card.cut
                                width: cardColumn.width
                                x: cardColumn.x
                                y: cardColumn.y + field.y
                            }
                        }
                    }
                    // Keeps the shown text on the current track while not editing.
                    Binding {
                        property: "text"
                        target: field
                        restoreMode: Binding.RestoreNone
                        value: Mixxx.TrackNotes.revision >= 0 ? root.player.fieldOf(root.info, card.modelData) : ""
                        when: !card.active
                    }
                    // Not editing: a tap anywhere on the field starts editing.
                    MouseArea {
                        anchors.fill: parent
                        enabled: !card.active && !root.layoutEditing && !!root.player.current
                        onClicked: root.startEdit(card.modelData, field)
                    }
                    DJ.PlayerIcon {
                        id: clearButton

                        color: "#c8c8d0"
                        height: Math.round(root.u * 1.0)
                        name: "close"
                        visible: card.active && field.length > 0
                        width: height

                        anchors {
                            right: syncDot.left
                            rightMargin: Math.round(root.u * 0.5)
                            verticalCenter: parent.verticalCenter
                        }
                        TapHandler {
                            margin: Math.round(root.u * 0.5)
                            onTapped: field.clear()
                        }
                    }
                    // Changed in FLXXX3, not synchronised with the computer yet.
                    Rectangle {
                        id: syncDot

                        readonly property var n: root.player.note

                        color: root.player.accent
                        height: Math.round(root.u * 0.45)
                        radius: height / 2
                        visible: root.player.hasNote && !n.synced && (card.modelData === "comment"
                            ? n.comment !== n.baseComment : !!(n.fields && n.fields[card.modelData] !== undefined))
                        width: height

                        anchors {
                            right: parent.right
                            rightMargin: Math.round(root.u * 0.8)
                            verticalCenter: parent.verticalCenter
                        }
                    }
                }
            }
        }
        // rekordbox playlists: the favourites (a tap puts the track in or takes it out) and
        // "Playlists" for all of them. Phone: at most two lines, the rest by swiping sideways.
        Flickable {
            id: playlistChips

            readonly property string trackId: root.player.rekordboxIdOf(root.info)
            readonly property var inLists: {
                root.player.listRevision;
                return trackId !== "" ? Mixxx.PcSync.playlistsOfTrack(trackId) : [];
            }

            clip: !root.player.desktop
            contentHeight: height
            contentWidth: root.player.desktop ? width : chipFlow.implicitWidth
            flickableDirection: Flickable.HorizontalFlick
            height: chipFlow.height
            interactive: contentWidth > width
            visible: Mixxx.PcSync.playlistsEditable && trackId !== "" && !root.layoutEditing
            width: parent.width

            Flow {
                id: chipFlow

                readonly property real chipHeight: Math.round(root.u * (root.player.desktop ? 1.9 : 2.4))
                readonly property int lines: favChips.count > 1 ? 2 : 1

                flow: root.player.desktop ? Flow.LeftToRight : Flow.TopToBottom
                height: root.player.desktop ? implicitHeight : topPadding + lines * chipHeight + (lines - 1) * spacing
                spacing: Math.round(root.u * 0.45)
                topPadding: Math.round(root.u * 0.2)
                width: root.player.desktop ? playlistChips.width : implicitWidth

                Repeater {
                    id: favChips

                    model: root.player.desktop || root.player.showFavs ? root.player.favEntries : []

                    Rectangle {
                        required property var modelData
                        readonly property bool inside: playlistChips.inLists.indexOf(modelData.id) >= 0

                        border.color: inside ? root.player.accent : Qt.rgba(1, 1, 1, 0.16)
                        border.width: 1
                        color: inside ? Qt.rgba(root.player.accent.r, root.player.accent.g, root.player.accent.b, 0.22) : (favTap.pressed ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(1, 1, 1, 0.06))
                        height: chipFlow.chipHeight
                        radius: height / 2
                        width: Math.min(playlistChips.width, favText.implicitWidth + favCount.width + Math.round(root.u * 2.1))

                        // How many tracks are in the playlist.
                        Text {
                            id: favCount

                            anchors.right: parent.right
                            anchors.rightMargin: Math.round(root.u * 0.8)
                            anchors.verticalCenter: parent.verticalCenter
                            color: parent.inside ? Qt.lighter(root.player.accent, 1.2) : "#8a8a96"
                            font.pixelSize: Math.round(root.f * 0.7)
                            text: String(parent.modelData.count)
                        }
                        Text {
                            id: favText

                            anchors.left: parent.left
                            anchors.leftMargin: Math.round(root.u * 0.8)
                            anchors.verticalCenter: parent.verticalCenter
                            color: parent.inside ? "#ffffff" : "#c8c8d0"
                            elide: Text.ElideRight
                            font.pixelSize: Math.round(root.f * 0.78)
                            font.weight: parent.inside ? Font.DemiBold : Font.Normal
                            text: (parent.inside ? "✓ " : "+ ") + parent.modelData.name
                            width: Math.min(implicitWidth, parent.width - favCount.width - Math.round(root.u * 2.1))
                        }
                        MouseArea {
                            id: favTap

                            anchors.fill: parent
                            onClicked: {
                                // Taken first: adding rebuilds the chips, this delegate is gone after it.
                                const player = root.player;
                                const id = parent.modelData.id;
                                if (parent.inside)
                                    Mixxx.PcSync.removeFromPlaylist(id, playlistChips.trackId);
                                else if (Mixxx.PcSync.addToPlaylist(id, playlistChips.trackId))
                                    player.rememberPlaylist(id);
                            }
                        }
                    }
                }
                // All playlists (and the favourites are chosen there with the star).
                Rectangle {
                    border.color: Qt.rgba(1, 1, 1, 0.16)
                    border.width: 1
                    color: allTap.pressed ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(1, 1, 1, 0.06)
                    height: chipFlow.chipHeight
                    radius: height / 2
                    width: allText.implicitWidth + Math.round(root.u * 1.6)

                    Text {
                        id: allText

                        anchors.centerIn: parent
                        color: root.player.accent
                        font.pixelSize: Math.round(root.f * 0.78)
                        font.weight: Font.DemiBold
                        text: playlistChips.inLists.length > 0 ? "Playlists (" + playlistChips.inLists.length + ") …" : "Add to playlist …"
                    }
                    MouseArea {
                        id: allTap

                        anchors.fill: parent
                        onClicked: root.player.openPlaylistPicker(playlistChips.trackId, root.player.fieldOf(root.info, "title"))
                    }
                }
            }
        }
        // Computer: the infos that are not changed here, in one line, and the file.
        Column {
            readonly property var i: root.info
            readonly property real bpm: Number(i.bpm || 0)

            spacing: Math.round(root.u * 0.2)
            topPadding: Math.round(root.u * 0.3)
            // Only when it fits above the bar of the window (small window: left out).
            visible: root.player.desktop && !!root.player.current
                && panel.y + (playlistChips.visible ? playlistChips.y + playlistChips.height : quickFlow.y + quickFlow.height)
                    + root.u * 2.2 < root.height - root.player.barHeight
            width: parent.width

            // One line (BPM and key are on the cover): year, length and the file.
            Text {
                color: "#7a7a84"
                elide: Text.ElideMiddle
                font.pixelSize: Math.round(root.f * 0.66)
                text: [String(parent.i.year || ""), parent.i.duration > 0 ? root.player.timeText(parent.i.duration) : "",
                    decodeURIComponent(String(parent.i.url || "").replace(/^file:\/\/\/?/, ""))]
                    .filter(t => t !== "").join("   ·   ")
                width: parent.width
            }
        }
    }

    // ---- SHUFFLE, PREVIOUS, PLAY, NEXT, REPEAT: at the bottom ----
    Item {
        id: controls

        // Computer: the bar at the bottom of the window has the buttons.
        visible: !root.editing && !root.player.desktop
        height: root.player.desktop ? 0 : Math.round(root.u * 5.8)
        width: panel.width
        x: panel.x

        anchors {
            bottom: parent.bottom
            bottomMargin: Math.round(root.u * 1.2) + root.player.navInset
        }

        Row {
            anchors.centerIn: parent
            spacing: Math.round(root.u * (root.wide ? 1.9 : 1.6))

            DJ.PlayerIcon {
                anchors.verticalCenter: parent.verticalCenter
                color: root.player.shuffle ? root.player.accent : "#9a9aa3"
                height: Math.round(root.u * 2.0)
                name: "shuffle"
                width: height

                TapHandler {
                    margin: root.u * 0.5
                    onTapped: root.player.shuffle = !root.player.shuffle
                }
            }
            DJ.PlayerIcon {
                anchors.verticalCenter: parent.verticalCenter
                color: "#ffffff"
                height: Math.round(root.u * 2.6)
                name: "prev"
                width: height

                TapHandler {
                    margin: root.u * 0.5
                    onTapped: root.player.previous()
                }
            }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                color: playTap.pressed ? Qt.darker(root.player.accent, 1.2) : root.player.accent
                height: Math.round(root.u * 5.2)
                radius: height / 2
                width: height

                DJ.PlayerIcon {
                    anchors.centerIn: parent
                    anchors.horizontalCenterOffset: root.player.playing ? 0 : Math.round(root.u * 0.15)
                    color: "#111111"
                    height: Math.round(root.u * 2.4)
                    name: root.player.playing ? "pause" : "play"
                    width: height
                }
                TapHandler {
                    id: playTap

                    onTapped: root.player.togglePlay()
                }
            }
            DJ.PlayerIcon {
                anchors.verticalCenter: parent.verticalCenter
                color: "#ffffff"
                height: Math.round(root.u * 2.6)
                name: "next"
                width: height

                TapHandler {
                    margin: root.u * 0.5
                    onTapped: root.player.next(false)
                }
            }
            DJ.PlayerIcon {
                anchors.verticalCenter: parent.verticalCenter
                color: root.player.repeat ? root.player.accent : "#9a9aa3"
                height: Math.round(root.u * 2.0)
                name: "repeat"
                width: height

                TapHandler {
                    margin: root.u * 0.5
                    onTapped: root.player.repeat = !root.player.repeat
                }
            }
        }
    }

    // ---- info page ----
    Rectangle {
        id: infoPage

        anchors.fill: parent
        color: root.player.bg
        visible: root.infoOpen
        z: 50

        // Nothing below reacts to touches.
        MouseArea {
            anchors.fill: parent
        }
        Item {
            id: infoHead

            height: Math.round(root.u * 3.6)

            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
                topMargin: root.player.topInset
            }
            DJ.PlayerIcon {
                id: infoBack

                color: "#ffffff"
                height: Math.round(root.u * 1.5)
                name: "back"
                width: height

                anchors {
                    left: parent.left
                    leftMargin: Math.round(root.u * 1.0)
                    verticalCenter: parent.verticalCenter
                }
                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -Math.round(root.u * 0.8)
                    onClicked: root.closeInfo()
                }
            }
            Text {
                anchors.left: infoBack.right
                anchors.leftMargin: Math.round(root.u * 0.8)
                anchors.right: doneButton.left
                anchors.rightMargin: Math.round(root.u * 0.6)
                anchors.verticalCenter: parent.verticalCenter
                color: "#ffffff"
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 1.2)
                font.weight: Font.Bold
                text: "Infos"
            }
            Rectangle {
                id: doneButton

                color: doneArea.pressed ? Qt.darker(root.player.accent, 1.2) : root.player.accent
                height: Math.round(root.u * 2.3)
                radius: height / 2
                width: doneText.implicitWidth + Math.round(root.u * 1.8)

                anchors {
                    right: parent.right
                    rightMargin: Math.round(root.u * 0.8)
                    verticalCenter: parent.verticalCenter
                }
                Text {
                    id: doneText

                    anchors.centerIn: parent
                    color: "#000000"
                    font.pixelSize: Math.round(root.f * 0.85)
                    font.weight: Font.DemiBold
                    text: "Done"
                }
                MouseArea {
                    id: doneArea

                    anchors.fill: parent
                    onClicked: root.closeInfo()
                }
            }
        }
        Flickable {
            id: infoFlick

            bottomMargin: Math.round(root.u * 2) + root.player.navInset
            clip: true
            contentHeight: infoColumn.height
            contentWidth: width

            anchors {
                bottom: parent.bottom
                left: parent.left
                right: parent.right
                top: infoHead.bottom
            }
            Column {
                id: infoColumn

                spacing: Math.round(root.u * 0.8)
                width: infoFlick.width - Math.round(root.u * 2.8)
                x: Math.round(root.u * 1.4)

                Repeater {
                    id: infoRepeater

                    model: root.infoTrack ? root.player.editFields : []

                    Column {
                        id: infoField

                        required property var modelData
                        readonly property string fieldId: modelData.id
                        readonly property alias editText: infoInput.text

                        spacing: Math.round(root.u * 0.25)
                        width: parent.width

                        Text {
                            color: "#8a8a96"
                            font.pixelSize: Math.round(root.f * 0.7)
                            text: infoField.modelData.t
                        }
                        Rectangle {
                            border.color: infoInput.activeFocus ? root.player.accent : "transparent"
                            border.width: 1
                            color: Qt.rgba(1, 1, 1, 0.08)
                            height: Math.max(Math.round(root.u * 2.8), infoInput.implicitHeight + Math.round(root.u * 0.6))
                            radius: Math.round(root.u * 0.5)
                            width: parent.width

                            TextArea {
                                id: infoInput

                                background: null
                                color: "#ffffff"
                                font.pixelSize: Math.round(root.f * 0.92)
                                inputMethodHints: Qt.ImhNoPredictiveText
                                text: root.player.fieldOf(root.infoTrack, infoField.fieldId)
                                wrapMode: TextEdit.Wrap

                                anchors {
                                    left: parent.left
                                    leftMargin: Math.round(root.u * 0.4)
                                    right: parent.right
                                    rightMargin: Math.round(root.u * 0.4)
                                    verticalCenter: parent.verticalCenter
                                }
                                // ENTER: on to the next field (a new line only in the comment).
                                Keys.onReturnPressed: event => {
                                    if (infoField.fieldId === "comment" && (event.modifiers & Qt.ShiftModifier)) {
                                        event.accepted = false;
                                        return;
                                    }
                                    infoInput.nextItemInFocusChain(true).forceActiveFocus();
                                }
                            }
                        }
                    }
                }
                // Stars
                Column {
                    spacing: Math.round(root.u * 0.25)
                    width: parent.width

                    Text {
                        color: "#8a8a96"
                        font.pixelSize: Math.round(root.f * 0.7)
                        text: "Rating"
                    }
                    Row {
                        spacing: Math.round(root.u * 0.3)

                        Repeater {
                            model: 5

                            Text {
                                required property int index

                                color: index < root.player.rating ? root.player.accent : Qt.rgba(1, 1, 1, 0.18)
                                font.pixelSize: Math.round(root.f * 1.8)
                                text: "★"

                                TapHandler {
                                    onTapped: root.player.setRating(parent.index + 1)
                                }
                            }
                        }
                    }
                }
                // What can not be changed here.
                Repeater {
                    model: root.infoOpen ? [
                        { t: "Key", v: root.player.keyShownOf(root.infoTrack) },
                        { t: "BPM", v: bpmProxy.value > 0 ? String(Math.round(bpmProxy.value * 10) / 10) : (root.infoTrack && root.infoTrack.bpm ? String(root.infoTrack.bpm) : "") },
                        { t: "Length", v: durationProxy.value > 0 ? root.player.timeText(durationProxy.value) : "" },
                        { t: "File", v: root.infoTrack ? decodeURIComponent(String(root.infoTrack.url || "").replace(/^file:\/\//, "")) : "" }] : []

                    Column {
                        required property var modelData

                        spacing: Math.round(root.u * 0.15)
                        visible: modelData.v !== ""
                        width: parent.width

                        Text {
                            color: "#8a8a96"
                            font.pixelSize: Math.round(root.f * 0.7)
                            text: parent.modelData.t
                        }
                        Text {
                            color: "#c8c8d0"
                            font.pixelSize: Math.round(root.f * 0.88)
                            text: parent.modelData.v
                            width: parent.width
                            wrapMode: Text.WrapAnywhere
                        }
                    }
                }
            }
        }
    }
}
