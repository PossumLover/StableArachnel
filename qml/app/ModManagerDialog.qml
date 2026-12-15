import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Qcm.Material as MD

MD.Dialog {
    id: root

    required property var manager
    property bool selected: false
    property bool hasWorkshop: false
    readonly property bool reviewing: selected && manager.preview.length > 0
    readonly property bool locked: manager.busy || reviewing

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(960, parent ? parent.width - 32 : 768)
    height: Math.min(760, parent ? parent.height - 32 : 568)
    modal: true
    focus: true
    standardButtons: Dialog.NoButton
    closePolicy: locked ? Popup.NoAutoClose : Popup.CloseOnEscape

    function openForGame(gameId, title, workshop, startBrowsing = false) {
        if (visible || manager.busy)
            return
        root.title = qsTr("Mods · %1").arg(title)
        hasWorkshop = !!workshop
        pages.currentIndex = 0
        browse.reset()
        local.reset()
        packs.reset()
        selected = manager.selectGame(gameId)
        open()
        if (selected && startBrowsing) {
            pages.currentIndex = 1
            browse.showWorkshop()
        }
    }

    onAboutToHide: browse.clearKey()

    contentItem: ColumnLayout {
        spacing: MD.Token.spacing.small

        RowLayout {
            visible: root.selected && !root.reviewing
            enabled: !root.manager.busy
            Layout.fillWidth: true
            spacing: MD.Token.spacing.extra_small
            Repeater {
                model: [qsTr("Installed"), qsTr("Browse"), qsTr("Import"), qsTr("Modpacks")]
                delegate: MD.Button {
                    required property int index
                    required property string modelData
                    objectName: "modTab" + index
                    Layout.fillWidth: true
                    text: modelData
                    icon.name: root.width < 720 ? "" : [MD.Token.icon.extension, MD.Token.icon.explore,
                                                        MD.Token.icon.upload, MD.Token.icon.folder_open][index]
                    Accessible.role: Accessible.PageTab
                    Accessible.selected: pages.currentIndex === index
                    mdState.type: pages.currentIndex === index ? MD.Enum.BtFilledTonal : MD.Enum.BtText
                    onClicked: pages.currentIndex = index
                }
            }
        }

        MD.Label {
            visible: root.reviewing
            text: qsTr("Review installation")
            typescale: MD.Token.typescale.title_large
        }
        MD.Label {
            visible: root.reviewing
            Layout.fillWidth: true
            text: qsTr("Only install mods you trust. Mods can run executable code and replace game files.")
            wrapMode: Text.Wrap
            color: MD.Token.color.error
        }
        MD.LinearIndicator {
            visible: root.manager.busy
            Layout.fillWidth: true
            indeterminate: true
            Accessible.name: qsTr("Working…")
        }
        MD.Label {
            Layout.fillWidth: true
            visible: text.length > 0
            textFormat: Text.PlainText
            text: root.manager.message || (!root.selected ? qsTr("Could not open mods for this game.") : "")
            color: root.manager.failed || !root.selected ? MD.Token.color.error : MD.Token.color.on_surface_variant
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            ToolTip.visible: truncated && statusHover.hovered
            ToolTip.text: text
            HoverHandler { id: statusHover }
        }

        StackLayout {
            id: pages
            objectName: "modPages"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            visible: root.selected && !root.reviewing
            enabled: !root.manager.busy
            ModList {
                manager: root.manager
                onRemoveRequested: entry => removal.ask(entry.id, entry.name, false)
                onCheckRequested: entry => {
                    pages.currentIndex = 1
                    browse.checkUpdate(entry)
                }
            }
            ModBrowse { id: browse; objectName: "modBrowse"; manager: root.manager }
            ModImport { id: local; objectName: "modImport"; manager: root.manager }
            ModPacks {
                id: packs
                manager: root.manager
                onDeleteRequested: name => removal.ask(name, name, true)
            }
        }
        ModList {
            objectName: "modReview"
            visible: root.reviewing
            enabled: !root.manager.busy
            Layout.fillWidth: true
            Layout.fillHeight: true
            manager: root.manager
            review: true
        }
        Item { visible: !root.selected; Layout.fillHeight: true }

        RowLayout {
            Layout.fillWidth: true
            enabled: !root.manager.busy
            MD.Button {
                objectName: "modWorkshop"
                visible: root.hasWorkshop && root.selected && !root.reviewing && pages.currentIndex !== 1
                text: qsTr("Steam Workshop")
                icon.name: MD.Token.icon.explore
                mdState.type: MD.Enum.BtFilledTonal
                onClicked: {
                    pages.currentIndex = 1
                    browse.showWorkshop()
                }
            }
            Item { Layout.fillWidth: true }
            MD.Button {
                visible: root.selected && !root.reviewing && pages.currentIndex < 2
                text: qsTr("Refresh")
                mdState.type: MD.Enum.BtText
                icon.name: MD.Token.icon.refresh
                onClicked: pages.currentIndex === 1 ? browse.search() : root.manager.refresh()
            }
            MD.Button {
                objectName: "modClose"
                visible: !root.reviewing
                text: qsTr("Close")
                onClicked: root.close()
            }
            MD.Button {
                objectName: "modDiscard"
                visible: root.reviewing
                text: qsTr("Discard")
                mdState.type: MD.Enum.BtText
                onClicked: root.manager.discard()
            }
            MD.Button {
                objectName: "modConfirm"
                visible: root.reviewing
                text: qsTr("Install")
                onClicked: root.manager.confirm()
            }
        }
    }

    MD.Dialog {
        id: removal
        property string key
        property string label
        property bool profile
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        focus: true
        width: Math.min(440, root.width)
        title: profile ? qsTr("Delete profile?") : qsTr("Remove mod?")
        standardButtons: Dialog.NoButton

        function ask(key, label, profile) {
            removal.key = key
            removal.label = label || key
            removal.profile = profile
            open()
        }

        contentItem: ColumnLayout {
            MD.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: removal.profile ? qsTr("Delete the saved profile “%1”?").arg(removal.label)
                                      : qsTr("Remove “%1” and its files? Other mods may depend on it.").arg(removal.label)
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                MD.Button {
                    text: qsTr("Cancel")
                    mdState.type: MD.Enum.BtText
                    onClicked: removal.close()
                }
                MD.Button {
                    objectName: "modDeleteConfirm"
                    enabled: !root.locked
                    text: removal.profile ? qsTr("Delete") : qsTr("Remove")
                    onClicked: {
                        removal.close()
                        if (removal.profile)
                            root.manager.deleteProfile(removal.key)
                        else
                            root.manager.remove(removal.key)
                    }
                }
            }
        }
    }
}
