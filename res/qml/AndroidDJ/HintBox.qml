import QtQuick 2.12

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// Short explanation of a button while the mouse rests on it (computer). One for the whole
// window. A plain item and not the ToolTip of Qt Quick Controls: that one is a popup, and while
// it was shown, clicks on the button below the mouse got lost.
Rectangle {
    id: hint

    // The item the hint belongs to.
    property Item target: null
    property string text: ""

    function showFor(item, text) {
        hint.visible = false;
        hint.target = item;
        hint.text = text;
        delay.restart();
    }
    function hideFor(item) {
        if (hint.target !== item)
            return;
        delay.stop();
        hint.visible = false;
        hint.target = null;
    }

    border.color: "#4a4a54"
    color: "#e8e8ec"
    enabled: false
    height: label.implicitHeight + 10
    radius: 3
    visible: false
    width: label.implicitWidth + 14
    z: 1000

    Text {
        id: label

        anchors.centerIn: parent
        color: "#202024"
        font.pixelSize: 12
        text: hint.text
    }
    Timer {
        id: delay

        interval: 600
        onTriggered: {
            if (!hint.target || hint.text === "")
                return;
            const p = hint.target.mapToItem(hint.parent, 0, 0);
            hint.x = Math.max(4, Math.min(hint.parent.width - hint.width - 4, p.x + (hint.target.width - hint.width) / 2));
            hint.y = p.y - hint.height - 4 >= 4 ? p.y - hint.height - 4 : p.y + hint.target.height + 4;
            hint.visible = true;
        }
    }
}
