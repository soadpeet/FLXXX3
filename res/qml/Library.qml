import "." as Skin
import Mixxx 1.0 as Mixxx
import Qt.labs.qmlmodels
import QtQml
import QtQuick
import QtQml.Models
import QtQuick.Layouts
import QtQuick.Controls 2.15
import QtQuick.Shapes 1.6
import "Theme"
import "Library" as LibraryComponent

Item {
    id: root

    property var sidebar: librarySources.sidebar()
    // Key notation of the UTILITY menu (set by the main window).
    property bool keyCamelot: true
    // UTILITY > MATCHING KEYS: key of the master deck (ChromaticKey, 0 = off), set by the main window.
    property int matchKeyId: 0
    // False while the library is closed (set by the main window).
    property bool scrollEnabled: true

    // FLXXX3 (BROWSE screen like the XDJ-RX3): name of the shown source
    // (stick or tablet), set by the main window.
    property string sourceTitle: ""
    // FLXXX3: folders of the tablet that are shown (empty = no folder filter).
    property var folderFilter: []
    // FLXXX3: PLAYLIST shows only the stick with this id (the source chosen on the
    // SOURCE screen; "TABLET" = no stick). Empty = all sticks.
    property string stickFilter: ""
    // FLXXX3 DJ mode: the sources that are switched on, in the order of the SOURCE screen:
    // { kind: "stick", id, title, tag, path } and { kind: "folders", title, tag, folders }.
    // Null: PLAYER mode (the filters above count).
    property var sourceGroups: null
    readonly property bool touchUi: Mixxx.Product.ui
    // FLXXX3: shown screen (BROWSE, PLAYLIST, SEARCH, TAG LIST, set by the
    // main window) and the lists that the app keeps (tag list, history, my lists).
    property string mode: "BROWSE"
    readonly property var store: listStore
    // The BROWSE screen with its state and functions (PLAYER mode drives it with its own look).
    readonly property var browse: browseLoader.item

    LibraryComponent.ListStore {
        id: listStore
    }

    function applySearch() {
        if (!root.touchUi && root.sidebar && root.sidebar.tracklist) {
            root.sidebar.tracklist.search(desktopLoader.item ? desktopLoader.item.searchText : "");
        }
    }
    function focusSearch() {
        if (root.touchUi || !desktopLoader.item) {
            return;
        }
        root.applySearch();
        desktopLoader.item.focusSearchField();
    }
    // Back to the first level of the BROWSE screen (category TRACK).
    // A playlist is on the screen (not ALL TRACKS).
    readonly property bool playlistOpen: !!browseLoader.item && browseLoader.item.openedList !== null && !browseLoader.item.allTracks

    function resetBrowse() {
        if (browseLoader.item) {
            // A source was chosen: all its tracks. The chosen category stays (ARTIST, KEY ...).
            browseLoader.item.forgetOpenedList();
            browseLoader.item.selectCategory(browseLoader.item.category);
        }
    }

    // Android: the desktop Browser (which activates row 0 "All..." when it is
    // created) does not exist. The sticks (row 1, Rekordbox) are the main
    // source, so activate them here; the tablet folders only on demand.
    Component.onCompleted: {
        if (root.touchUi && root.sidebar) {
            root.sidebar.activate(root.sidebar.index(1, 0));
        }
    }

    LibraryComponent.SourceTree {
        id: librarySources
    }
    Loader {
        id: desktopLoader

        active: !root.touchUi
        anchors.fill: parent
        sourceComponent: desktopComponent
    }
    Loader {
        id: browseLoader

        active: root.touchUi
        anchors.fill: parent
        sourceComponent: browseComponent
    }
    Component {
        id: browseComponent

        LibraryComponent.BrowseScreen {
            library: root
        }
    }
    Component {
        id: desktopComponent

        Item {
            property alias searchText: searchField.text

            function focusSearchField() {
                searchField.forceActiveFocus(Qt.ShortcutFocusReason);
                searchField.selectAll();
            }

    TextField {
        id: searchField

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        placeholderText: qsTranslate("WSearchLineEdit", "Search...")

        onTextChanged: root.applySearch()
    }
    SplitView {
        id: librarySplitView

        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: searchField.bottom
        orientation: Qt.Horizontal

        handle: Rectangle {
            id: handleDelegate

            property color handleColor: SplitHandle.pressed || SplitHandle.hovered ? Theme.panelSplitterHandleActive : Theme.panelSplitterHandle
            property int handleSize: SplitHandle.pressed || SplitHandle.hovered ? 6 : 5

            clip: true
            color: Theme.panelSplitterBackground
            implicitHeight: 8
            implicitWidth: 8

            containmentMask: Item {
                height: librarySplitView.height
                width: 8
                x: (handleDelegate.width - width) / 2
            }

            ColumnLayout {
                anchors.centerIn: parent

                Repeater {
                    model: 3

                    Rectangle {
                        color: handleColor
                        height: handleSize
                        radius: handleSize
                        width: handleSize
                    }
                }
            }
        }

        SplitView {
            id: sideBarSplitView

            SplitView.maximumWidth: 550
            SplitView.minimumWidth: Mixxx.Product.ui ? 125 : 150
            // Narrow source list on the Android touch UI: more room for titles.
            SplitView.preferredWidth: root.width * (Mixxx.Product.ui ? 0.14 : 0.15)
            orientation: Qt.Vertical

            handle: Rectangle {
                id: handleDelegate

                property color handleColor: SplitHandle.pressed || SplitHandle.hovered ? Theme.panelSplitterHandleActive : Theme.panelSplitterHandle
                property int handleSize: SplitHandle.pressed || SplitHandle.hovered ? 6 : 5

                clip: true
                color: Theme.panelSplitterBackground
                implicitHeight: 8
                implicitWidth: 8

                containmentMask: Item {
                    height: 8
                    width: sideBarSplitView.width
                    x: (handleDelegate.width - width) / 2
                }

                RowLayout {
                    anchors.centerIn: parent

                    Repeater {
                        model: 3

                        Rectangle {
                            color: handleColor
                            height: handleSize
                            radius: handleSize
                            width: handleSize
                        }
                    }
                }
            }

            LibraryComponent.Browser {
                SplitView.fillHeight: true
                SplitView.minimumHeight: 200
                SplitView.preferredHeight: 500
                model: root.sidebar
            }
            Skin.PreviewDeck {
                // Placeholder only; not shown in the Android touch UI.
                visible: !Mixxx.Product.ui
                SplitView.maximumHeight: 200
                SplitView.minimumHeight: 100
                SplitView.preferredHeight: 100
            }
        }
        LibraryComponent.TrackList {
            SplitView.fillHeight: true

            // FIXME: this is necessary to prevent the header label to render outside of the table when horizontally scrolling: https://github.com/mixxxdj/mixxx/pull/14514#issuecomment-3311914346
            clip: true
            model: root.sidebar.tracklist
        }
    }
    }
    }
}
