import QtQuick
import QtQuick.Dialogs

// ADVANCED SETTINGS > LIBRARY (computer only, loaded with a Loader): the folder dialog of the
// system for the new place of the library. chosen(path) gives a local path ("C:/Music/...").
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
FolderDialog {
    id: dialog

    signal chosen(string path)

    title: "Folder for the FLXXX3 library"

    onAccepted: {
        let path = decodeURIComponent(dialog.selectedFolder.toString());
        // file:///C:/x (Windows) or file:///home/x
        path = path.replace(/^file:\/\/\/(?=[A-Za-z]:)/, "").replace(/^file:\/\//, "");
        dialog.chosen(path);
    }
}
