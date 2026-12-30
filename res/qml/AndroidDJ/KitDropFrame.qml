import QtQuick 2.12
import "Kit.js" as Kit
import "." as DJ

// The dashed frame of a place where files can be dropped. active: they are held over it.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Canvas {
    id: root

    property bool active: false
    readonly property string tone: active ? Kit.accent : "#45454f"

    onHeightChanged: requestPaint()
    onToneChanged: requestPaint()
    onWidthChanged: requestPaint()
    onPaint: {
        const c = getContext("2d");
        c.reset();
        c.strokeStyle = tone;
        c.lineWidth = 2;
        c.setLineDash([5, 4]);
        c.beginPath();
        c.roundedRect(1.5, 1.5, width - 3, height - 3, 16, 16);
        c.stroke();
    }
}
