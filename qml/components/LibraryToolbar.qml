pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Arachnel.Core 1.0
import Qcm.Material as MD

ColumnLayout {
    spacing: MD.Token.spacing.medium
    RowLayout {
        Layout.fillWidth: true
        spacing: MD.Token.spacing.small
        LauncherSearchField {
            objectName: "librarySearch"
            Layout.fillWidth: true
            placeholderText: qsTr("Search library")
            text: Core.libraryView.search
            onTextChanged: { if (Core.libraryView.search !== text) Core.libraryView.search = text }
        }
        LauncherComboBox {
            objectName: "librarySort"
            model: [qsTr("Title"), qsTr("Recently played"), qsTr("Most played")]
            currentIndex: Core.libraryView.sortMode
            onActivated: Core.libraryView.sortMode = currentIndex
            Accessible.name: qsTr("Sort library")
        }
    }
    Flow {
        Layout.fillWidth: true
        spacing: MD.Token.spacing.extra_small
        Repeater {
            model: [
                { status: "", label: qsTr("All games") },
                { status: "backlog", label: qsTr("Backlog") },
                { status: "playing", label: qsTr("Playing") },
                { status: "completed", label: qsTr("Completed") },
                { status: "unorganized", label: qsTr("Unorganized") }
            ]
            MD.FilterChip {
                id: filterChip
                required property var modelData
                objectName: "libraryFilter_" + modelData.status
                text: modelData.label
                checked: Core.libraryView.playStatus === modelData.status
                onClicked: {
                    Core.libraryView.playStatus = modelData.status
                    // Clicking toggles checked and drops the binding; the filter owns the state.
                    checked = Qt.binding(() => Core.libraryView.playStatus === filterChip.modelData.status)
                }
            }
        }
    }
}
