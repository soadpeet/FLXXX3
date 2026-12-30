.pragma library
// The colours of the windows of PLAYER / PREPARATION on the computer (Kit*.qml).
// AI disclaimer: this file was written autonomously by an AI agent (Claude).

const accent = "#ff7a1a";
const text = "#ececf1";
const dim = "#8e8e9a";
const good = "#5fcf8a";
const warn = "#ffb35c";
const bad = "#ff7b86";
const soft = "#0fffffff";
const card = "#0affffff";

// "#rrggbb" with an opacity from 0 to 1.
function tint(color, much) {
    return "#" + Math.round(much * 255).toString(16).padStart(2, "0") + color.slice(1);
}
