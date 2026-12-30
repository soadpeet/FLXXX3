import "../" as Skin
import QtQuick 2.12
import QtQuick.Controls 2.12
import "Kit.js" as Kit
import "." as DJ

// A window of PLAYER / PREPARATION on the computer: title, X at the top right, the rest is up to
// the one who uses it (from `top` on). locked: it cannot be closed now.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Skin.FitPopup {
    id: root

    property string title: ""
    property bool locked: false
    // Where the content starts, below the title.
    readonly property int top: 60

    closePolicy: locked ? Popup.NoAutoClose : Popup.CloseOnEscape
    designHeight: 760
    designPadding: 24
    designWidth: 1180
    focus: true
    modal: true

    background: Rectangle {
        border.color: "#17ffffff"
        color: "#131317"
        radius: 22 * root.fit

        // Clicks on free space of the window stay in it.
        MouseArea {
            acceptedButtons: Qt.AllButtons
            anchors.fill: parent
        }
    }
    enter: Transition {
        NumberAnimation {
            duration: 140
            from: 0
            property: "opacity"
            to: 1
        }
    }

    Text {
        color: Kit.text
        font.pixelSize: 24
        font.weight: Font.DemiBold
        height: 40
        text: root.title
        verticalAlignment: Text.AlignVCenter
    }
    DJ.KitRound {
        anchors.right: parent.right
        enabled: !root.locked
        y: 2
        onClicked: root.close()
    }
}
