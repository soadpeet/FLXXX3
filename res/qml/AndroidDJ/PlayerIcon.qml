import QtQuick

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// PLAYER mode: simple line icons, drawn (the fonts of the devices do not all have the symbols).
// name: play, pause, next, prev, back, down, search, more, shuffle, repeat, edit, source, close
Canvas {
    id: root

    property string name: "play"
    property color color: "#ffffff"
    property real lineWidth: Math.max(1.5, width * 0.085)

    implicitHeight: 24
    implicitWidth: 24

    onColorChanged: requestPaint()
    onNameChanged: requestPaint()
    onHeightChanged: requestPaint()
    onWidthChanged: requestPaint()

    onPaint: {
        const c = getContext("2d");
        c.reset();
        const w = width, h = height;
        c.strokeStyle = root.color;
        c.fillStyle = root.color;
        c.lineWidth = root.lineWidth;
        c.lineCap = "round";
        c.lineJoin = "round";
        function tri(x0, y0, x1, y1, x2, y2) {
            c.beginPath();
            c.moveTo(x0, y0);
            c.lineTo(x1, y1);
            c.lineTo(x2, y2);
            c.closePath();
            c.fill();
        }
        function line(pts) {
            c.beginPath();
            c.moveTo(pts[0] * w, pts[1] * h);
            for (let i = 2; i < pts.length; i += 2)
                c.lineTo(pts[i] * w, pts[i + 1] * h);
            c.stroke();
        }
        switch (root.name) {
        case "play":
            tri(w * 0.24, h * 0.14, w * 0.86, h * 0.5, w * 0.24, h * 0.86);
            break;
        case "pause":
            c.fillRect(w * 0.22, h * 0.15, w * 0.19, h * 0.7);
            c.fillRect(w * 0.59, h * 0.15, w * 0.19, h * 0.7);
            break;
        case "next":
            tri(w * 0.16, h * 0.18, w * 0.68, h * 0.5, w * 0.16, h * 0.82);
            c.fillRect(w * 0.7, h * 0.18, w * 0.13, h * 0.64);
            break;
        case "prev":
            tri(w * 0.84, h * 0.18, w * 0.32, h * 0.5, w * 0.84, h * 0.82);
            c.fillRect(w * 0.17, h * 0.18, w * 0.13, h * 0.64);
            break;
        case "back":
            line([0.62, 0.18, 0.3, 0.5, 0.62, 0.82]);
            break;
        case "down":
            line([0.18, 0.36, 0.5, 0.66, 0.82, 0.36]);
            break;
        case "close":
            line([0.22, 0.22, 0.78, 0.78]);
            line([0.78, 0.22, 0.22, 0.78]);
            break;
        case "search":
            c.beginPath();
            c.arc(w * 0.43, h * 0.43, w * 0.26, 0, 2 * Math.PI);
            c.stroke();
            line([0.62, 0.62, 0.84, 0.84]);
            break;
        case "more":
            for (let i = 0; i < 3; ++i) {
                c.beginPath();
                c.arc(w * 0.5, h * (0.22 + i * 0.28), w * 0.075, 0, 2 * Math.PI);
                c.fill();
            }
            break;
        case "shuffle":
            line([0.12, 0.3, 0.32, 0.3, 0.68, 0.7, 0.86, 0.7]);
            line([0.12, 0.7, 0.32, 0.7, 0.68, 0.3, 0.86, 0.3]);
            line([0.76, 0.2, 0.88, 0.3, 0.76, 0.4]);
            line([0.76, 0.6, 0.88, 0.7, 0.76, 0.8]);
            break;
        case "repeat":
            line([0.2, 0.55, 0.2, 0.32, 0.8, 0.32]);
            line([0.68, 0.2, 0.8, 0.32, 0.68, 0.44]);
            line([0.8, 0.45, 0.8, 0.68, 0.2, 0.68]);
            line([0.32, 0.56, 0.2, 0.68, 0.32, 0.8]);
            break;
        case "edit":
            line([0.2, 0.8, 0.26, 0.6, 0.66, 0.2, 0.8, 0.34, 0.4, 0.74, 0.2, 0.8]);
            break;
        case "source":
            // a USB plug
            line([0.5, 0.88, 0.5, 0.5]);
            c.strokeRect(w * 0.3, h * 0.12, w * 0.4, h * 0.38);
            line([0.42, 0.24, 0.42, 0.3]);
            line([0.58, 0.24, 0.58, 0.3]);
            break;
        }
    }
}
