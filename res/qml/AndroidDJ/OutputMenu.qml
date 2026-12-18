import "../" as Skin
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls 2.12
import "." as DJ

// UTILITY > OUTPUT (Windows, DJ mode): the settings of the outputs in one place: MASTER (mono or
// stereo) and STREAM OUTPUT. More points can be added below.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Item {
    id: root

    readonly property bool opened: popup.opened || streamPicker.opened

    function open() {
        popup.open();
    }

    Mixxx.ControlProxy { id: monoMixdown; group: "[Master]"; key: "mono_mixdown" }

    Skin.FitPopup {
        // ESC closes it (keyboard focus while open).
        focus: true
        id: popup

        closePolicy: Popup.CloseOnEscape
        designHeight: 360
        designWidth: 560
        modal: true

        background: Rectangle {
            border.color: "#5a5a5a"
            color: "#141414"
        }

        Column {
            anchors.fill: parent
            spacing: 14

            Text {
                color: "#ffffff"
                font.bold: true
                font.pixelSize: 22
                text: "OUTPUT"
            }
            Column {
                spacing: 4

                DJ.FieldLabel { font.pixelSize: 15; text: "MASTER" }
                DJ.Segmented {
                    currentIndex: monoMixdown.value > 0 ? 0 : 1
                    fontSize: 16
                    height: 46
                    labels: ["MONO", "STEREO"]
                    width: 260

                    onActivated: index => monoMixdown.value = index === 0 ? 1 : 0
                }
            }
            // STREAM OUTPUT: the set also to a second playback device, e.g. a virtual audio cable
            // for streaming (the main output usually runs over ASIO).
            Column {
                spacing: 4
                visible: Mixxx.StreamOutput.available

                DJ.FieldLabel { font.pixelSize: 15; text: "STREAM OUTPUT" }
                Rectangle {
                    readonly property string status: Mixxx.StreamOutput.status

                    border.color: status === "running" ? "#3ad06a" : (Mixxx.StreamOutput.device !== "" && status !== "starting" ? "#ff6060" : "#cfcfcf")
                    color: streamTap.pressed ? "#3a3a3a" : "#2a2a2a"
                    height: 46
                    width: 400

                    Text {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        color: "#ffffff"
                        elide: Text.ElideRight
                        font.bold: true
                        font.pixelSize: 16
                        horizontalAlignment: Text.AlignHCenter
                        // Off, the device (green frame while it runs), or the error.
                        text: Mixxx.StreamOutput.device === "" ? "OFF"
                            : (parent.status === "running" || parent.status === "starting" ? Mixxx.StreamOutput.device : parent.status)
                        verticalAlignment: Text.AlignVCenter
                    }
                    TapHandler {
                        id: streamTap

                        onTapped: streamPicker.open()
                    }
                }
            }
            Rectangle {
                border.color: "#5a5a5a"
                color: closeTap.pressed ? "#3a3a3a" : "#202020"
                height: 50
                width: 160

                Text {
                    anchors.centerIn: parent
                    color: "#ffffff"
                    font.pixelSize: 18
                    text: "CLOSE"
                }
                TapHandler {
                    id: closeTap

                    onTapped: popup.close()
                }
            }
        }
    }
    DJ.StreamOutputPicker {
        id: streamPicker
    }
}
