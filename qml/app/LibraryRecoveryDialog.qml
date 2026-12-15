import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Dialog {
    id: root

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(600, parent ? parent.width - 32 : 600)
    modal: true
    focus: true
    closePolicy: Popup.NoAutoClose
    standardButtons: Dialog.NoButton
    visible: LibraryRecovery.pending
    title: confirming ? qsTr("Start with an empty library?") : qsTr("Recover your library")

    property bool confirming: false
    readonly property bool hasBackup: LibraryRecovery.backupCount >= 0

    contentItem: ColumnLayout {
        spacing: MD.Token.spacing.medium

        MD.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: root.confirming
                  ? qsTr("Sprout will create an empty library. Future changes may replace the backup. Installed games and game saves are not deleted.")
                  : qsTr("Sprout could not load library.json. Library changes are paused. The original file will be kept before any replacement.")
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: backupRow.implicitHeight + 32
            radius: MD.Token.shape.corner.large
            color: MD.Token.color.surface_container_low
            RowLayout {
                id: backupRow
                anchors.centerIn: parent
                width: parent.width - 32
                spacing: MD.Token.spacing.medium
                MD.Icon {
                    name: MD.Token.icon.save
                    color: root.hasBackup ? MD.Token.color.primary : MD.Token.color.error
                }
                MD.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    typescale: MD.Token.typescale.title_medium
                    text: root.hasBackup
                          ? qsTr("Backup from %1 · Games: %2")
                              .arg(LibraryRecovery.backupDate.toLocaleString(Qt.locale(), Locale.ShortFormat))
                              .arg(LibraryRecovery.backupCount)
                          : qsTr("No valid library backup was found.")
                }
            }
        }
        MD.Label {
            visible: LibraryRecovery.error.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            color: MD.Token.color.error
            text: LibraryRecovery.error
        }
        Flow {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small

            MD.Button {
                visible: !root.confirming && root.hasBackup
                text: qsTr("Restore backup")
                icon.name: MD.Token.icon.update
                mdState.type: MD.Enum.BtFilled
                onClicked: LibraryRecovery.restore()
            }
            MD.Button {
                visible: !root.confirming
                text: qsTr("Retry")
                mdState.type: MD.Enum.BtFilledTonal
                onClicked: LibraryRecovery.retry()
            }
            MD.Button {
                visible: root.confirming
                text: qsTr("Cancel")
                onClicked: root.confirming = false
            }
            MD.Button {
                text: root.confirming ? qsTr("Create empty library") : qsTr("Start empty…")
                mdState.type: root.confirming ? MD.Enum.BtFilledTonal : MD.Enum.BtText
                onClicked: {
                    if (root.confirming) {
                        root.confirming = false
                        LibraryRecovery.startEmpty()
                    } else {
                        root.confirming = true
                    }
                }
            }
            MD.Button {
                visible: !root.confirming
                text: qsTr("Quit without changes")
                mdState.type: MD.Enum.BtText
                onClicked: Core.requestQuit()
            }
        }
    }
}
