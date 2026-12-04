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

    // Leaving the screen saves the comment.
    Connections {
        function onNowPlayingOpenChanged() {
            if (!root.player.nowPlayingOpen && commentField.activeFocus)
                root.finishComment();
        }

        target: root.player
    }
    // The screen follows the finger when swiping down.
    readonly property bool dragging: swipe.active
    readonly property real dragOffset: swipe.active ? Math.max(0, swipe.translation.y) : 0
    // Comment editing: the track it belongs to, and how far the screen moves up so that
    // the comment stays above the keyboard.
    property var editTrack: null
    property real editShift: 0

    function finishComment() {
        commentField.focus = false;
        root.forceActiveFocus();
    }
    function saveComment() {
        root.editShift = 0;
        Qt.inputMethod.hide();
        const track = root.editTrack;
        root.editTrack = null;
        if (!track)
            return;
        const text = commentField.text.trim();
        const current = root.player.current;
        if (current && current.url === track.url) {
            if (text !== root.player.comment)
                root.player.setComment(text);
            return;
        }
        // The track changed while editing: the comment still goes to its own track.
        const old = Mixxx.TrackNotes.note(track.url);
        const rating = old && old.rating !== undefined ? old.rating : (track.rating || 0);
        Mixxx.TrackNotes.setNote(track, rating, text);
    }

    color: Qt.darker(player.accent, 5.5)

    Mixxx.ControlProxy { id: positionProxy; group: "[Channel1]"; key: "playposition" }
    Mixxx.ControlProxy { id: durationProxy; group: "[Channel1]"; key: "duration" }
    Mixxx.ControlProxy { id: bpmProxy; group: "[Channel1]"; key: "file_bpm" }
    Mixxx.ControlProxy { id: loadedProxy; group: "[Channel1]"; key: "track_loaded" }

    // Nothing below reacts to touches (the swipe below still works).
    MouseArea {
        acceptedButtons: Qt.AllButtons
        anchors.fill: parent

        onPressed: {
            if (commentField.activeFocus)
                root.finishComment();
        }
    }
    // Swipe down: back to the library.
    DragHandler {
        id: swipe

        target: null
        xAxis.enabled: false

        onActiveChanged: {
            if (!active && translation.y > root.u * 2.5)
                root.player.nowPlayingOpen = false;
        }
    }

    // ---- top: back to the library ----
    Item {
        id: top

        height: Math.round(root.u * 3.6)

        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
        }

        // Grip: shows that the screen can be swiped down.
        Rectangle {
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
                    text: "Bibliothek"
                }
            }
            TapHandler {
                id: libraryTap

                margin: Math.round(root.u * 0.6)
                onTapped: root.player.nowPlayingOpen = false
            }
        }
        Text {
            color: "#c8c8d0"
            font.pixelSize: Math.round(root.f * 0.8)
            text: root.player.queue.length > 0 ? (root.player.queueIndex + 1) + " / " + root.player.queue.length : ""

            anchors {
                right: parent.right
                rightMargin: Math.round(root.u * 1.0)
                verticalCenter: libraryButton.verticalCenter
            }
        }
    }

    // ---- cover ----
    Rectangle {
        id: cover

        transform: Translate {
            y: -root.editShift

            Behavior on y {
                NumberAnimation {
                    duration: 180
                    easing.type: Easing.OutCubic
                }
            }
        }

        readonly property real size: root.wide
                ? Math.min(root.height - top.height - 2 * root.u, root.width * 0.42)
                : Math.min(root.width - 4 * root.u, root.height * 0.4)

        clip: true
        color: root.player.accent
        height: size
        radius: Math.round(root.u * 0.8)
        width: size
        x: root.wide ? Math.round(root.u * 2) : Math.round((root.width - size) / 2)
        y: top.height + (root.wide ? Math.round((root.height - top.height - size) / 2) - root.u : Math.round(root.u * 0.4))

        // Without a cover: the first letter on the colour of the track.
        Text {
            anchors.centerIn: parent
            color: Qt.darker(root.player.accent, 2.2)
            font.pixelSize: Math.round(cover.size * 0.42)
            font.weight: Font.Bold
            text: String(root.info.title || "").trim().charAt(0).toUpperCase()
            visible: coverImage.status !== Image.Ready
        }
        Image {
            id: coverImage

            anchors.fill: parent
            asynchronous: true
            fillMode: Image.PreserveAspectCrop
            source: root.info.cover || ""
            sourceSize: Qt.size(600, 600)
        }
    }

    // ---- everything below (upright) or right of the cover (wide) ----
    Column {
        id: panel

        transform: Translate {
            y: -root.editShift

            Behavior on y {
                NumberAnimation {
                    duration: 180
                    easing.type: Easing.OutCubic
                }
            }
        }

        spacing: Math.round(root.u * (root.wide ? 0.9 : 0.75))
        width: root.wide ? root.width - cover.width - 6 * root.u : root.width - 3 * root.u
        x: root.wide ? cover.x + cover.width + 2 * root.u : Math.round(1.5 * root.u)
        y: root.wide ? Math.round((root.height - height) / 2) : cover.y + cover.height + Math.round(root.u * 1.0)

        // Title and artist, key and BPM.
        Column {
            spacing: Math.round(root.u * 0.2)
            width: parent.width

            Text {
                color: "#ffffff"
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 1.35)
                font.weight: Font.Bold
                horizontalAlignment: root.wide ? Text.AlignLeft : Text.AlignHCenter
                text: root.info.title || ""
                width: parent.width
            }
            Text {
                color: "#c8c8d0"
                elide: Text.ElideRight
                font.pixelSize: Math.round(root.f * 0.92)
                horizontalAlignment: root.wide ? Text.AlignLeft : Text.AlignHCenter
                text: {
                    const parts = [];
                    if (root.info.artist)
                        parts.push(root.info.artist);
                    if (root.info.keyText)
                        parts.push(root.info.keyText);
                    if (bpmProxy.value > 0)
                        parts.push(Math.round(bpmProxy.value) + " BPM");
                    return parts.join("  ·  ");
                }
                width: parent.width
            }
        }
        // Stars: a tap sets them, a tap on the current number removes them. Sliding over
        // them sets the number under the finger when it is lifted.
        Row {
            id: starRow

            // While sliding: the number under the finger, otherwise -1.
            property int dragRating: -1
            readonly property int shown: dragRating >= 0 ? dragRating : root.player.rating

            function ratingAt(x) {
                return Math.max(0, Math.min(5, Math.ceil(x / (width / 5))));
            }

            anchors.horizontalCenter: root.wide ? undefined : parent.horizontalCenter
            spacing: Math.round(root.u * 0.3)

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

                    height: Math.round(root.u * 2.4)
                    width: height

                    Text {
                        anchors.centerIn: parent
                        color: parent.index < starRow.shown ? "#f5b942" : Qt.rgba(1, 1, 1, 0.18)
                        font.pixelSize: Math.round(root.f * 2.0)
                        text: "★"
                    }
                    TapHandler {
                        onTapped: root.player.setRating(parent.index + 1)
                    }
                }
            }
        }
        // Waveform as seek bar: tap or drag jumps there.
        Column {
            spacing: Math.round(root.u * 0.25)
            width: parent.width

            Item {
                height: Math.round(root.u * 2.6)
                width: parent.width

                Skin.WaveformOverview {
                    anchors.fill: parent
                    backgroundColor: "transparent"
                    group: "[Channel1]"
                    visible: loadedProxy.value > 0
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
        // SHUFFLE, PREVIOUS, PLAY, NEXT, REPEAT
        Item {
            height: Math.round(root.u * 5.8)
            width: parent.width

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
        // The comment: edited right here. A tap starts, ENTER, a tap elsewhere or
        // leaving the screen saves it.
        Rectangle {
            id: commentCard

            border.color: commentField.activeFocus ? root.player.accent : "transparent"
            border.width: 1
            color: commentField.activeFocus ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(1, 1, 1, 0.08)
            height: Math.max(Math.round(root.u * 3.2), commentField.implicitHeight + Math.round(root.u * 0.8))
            radius: Math.round(root.u * 0.6)
            width: parent.width

            DJ.PlayerIcon {
                id: editIcon

                color: root.player.accent
                height: Math.round(root.u * 1.1)
                name: "edit"
                width: height

                anchors {
                    left: parent.left
                    leftMargin: Math.round(root.u * 0.8)
                    verticalCenter: parent.verticalCenter
                }
            }
            TextArea {
                id: commentField

                background: null
                color: "#ffffff"
                font.pixelSize: Math.round(root.f * 0.9)
                inputMethodHints: Qt.ImhNoPredictiveText
                leftPadding: 0
                placeholderText: "Kommentar hinzufügen"
                placeholderTextColor: "#9a9aa3"
                rightPadding: 0
                wrapMode: TextEdit.Wrap

                anchors {
                    left: editIcon.right
                    leftMargin: Math.round(root.u * 0.7)
                    right: clearButton.visible ? clearButton.left : syncDot.left
                    rightMargin: Math.round(root.u * 0.5)
                    verticalCenter: parent.verticalCenter
                }
                Keys.onReturnPressed: event => {
                    if (event.modifiers & Qt.ShiftModifier) {
                        event.accepted = false;
                        return;
                    }
                    root.finishComment();
                }
                Keys.onEnterPressed: root.finishComment()
                onActiveFocusChanged: {
                    if (activeFocus) {
                        root.editTrack = root.player.current;
                        root.editShift = Math.max(0, commentCard.mapToItem(root, 0, 0).y - top.height - root.u);
                    } else {
                        root.saveComment();
                    }
                }
            }
            // Keeps the shown text on the current track while not editing.
            Binding {
                property: "text"
                target: commentField
                value: root.player.comment
                when: !commentField.activeFocus
            }
            DJ.PlayerIcon {
                id: clearButton

                color: "#c8c8d0"
                height: Math.round(root.u * 1.0)
                name: "close"
                visible: commentField.activeFocus && commentField.length > 0
                width: height

                anchors {
                    right: syncDot.left
                    rightMargin: Math.round(root.u * 0.5)
                    verticalCenter: parent.verticalCenter
                }
                TapHandler {
                    margin: Math.round(root.u * 0.5)
                    onTapped: commentField.clear()
                }
            }
            // Changed in FLXXX3, not synchronised with the computer yet.
            Rectangle {
                id: syncDot

                color: root.player.accent
                height: Math.round(root.u * 0.45)
                radius: height / 2
                visible: root.player.hasNote && !root.player.note.synced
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
