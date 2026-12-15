import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Qcm.Material as MD

ListView {
    id: list
    required property var manager
    property bool review: false
    signal removeRequested(var entry)
    signal checkRequested(var entry)
    readonly property int activeCount: manager.installed.filter(mod => !!mod.enabled).length

    header: MD.Label {
        visible: !list.review && list.count > 0
        width: list.width - 16
        height: !list.review && list.count > 0 ? implicitHeight + 16 : 0
        verticalAlignment: Text.AlignVCenter
        wrapMode: Text.Wrap
        text: qsTr("%1 enabled · %2 installed").arg(list.activeCount).arg(list.count)
        typescale: MD.Token.typescale.label_large
        color: MD.Token.color.on_surface_variant
    }

    function versionText(item) {
        if (item.source !== "workshop")
            return item.version || ""
        if (/^\d{10}$/.test(item.version || ""))
            return new Date(Number(item.version) * 1000).toLocaleDateString(Qt.locale(), Locale.ShortFormat)
        return ""
    }

    model: review ? manager.preview : manager.installed
    clip: true
    spacing: MD.Token.spacing.small
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: MD.ScrollBar {}

    ColumnLayout {
        parent: list
        anchors.centerIn: parent
        visible: !list.count && !list.review && !list.manager.busy
        width: Math.min(400, parent.width - 32)
        spacing: MD.Token.spacing.small
        Rectangle {
            visible: list.height >= 200
            Layout.alignment: Qt.AlignHCenter
            Layout.bottomMargin: MD.Token.spacing.small
            implicitWidth: 72
            implicitHeight: 72
            radius: width / 2
            color: MD.Token.color.primary_container
            MD.Icon {
                anchors.centerIn: parent
                name: MD.Token.icon.extension
                size: 36
                color: MD.Token.color.on_primary_container
            }
        }
        MD.Label {
            Layout.fillWidth: true
            text: qsTr("No mods installed")
            typescale: MD.Token.typescale.title_large
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
        MD.Label {
            Layout.fillWidth: true
            text: qsTr("Find mods in Browse or use Import to add a file or folder from your computer.")
            typescale: MD.Token.typescale.body_medium
            color: MD.Token.color.on_surface_variant
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }
    }

    delegate: Rectangle {
        id: card
        required property var modelData
        readonly property var entry: modelData
        readonly property var files: entry.files || []
        property int shown: list.review ? 10 : 0
        width: list.width - 16
        height: details.implicitHeight + 24
        radius: MD.Token.shape.corner.large
        color: MD.Token.color.surface_container_low

        ColumnLayout {
            id: details
            x: 16
            y: 12
            width: parent.width - 32
            spacing: MD.Token.spacing.extra_small
            RowLayout {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.medium
                Rectangle {
                    visible: card.width >= 360
                    implicitWidth: 40
                    implicitHeight: 40
                    radius: MD.Token.shape.corner.medium
                    color: card.entry.enabled === false ? MD.Token.color.surface_container_highest
                                                        : MD.Token.color.primary_container
                    MD.Icon {
                        anchors.centerIn: parent
                        name: MD.Token.icon.extension
                        size: 22
                        color: card.entry.enabled === false ? MD.Token.color.on_surface_variant
                                                            : MD.Token.color.on_primary_container
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    MD.Label {
                        Layout.fillWidth: true
                        typescale: MD.Token.typescale.title_medium
                        font.weight: Font.DemiBold
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        text: card.entry.name || card.entry.id
                    }
                    MD.Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        typescale: MD.Token.typescale.body_small
                        color: MD.Token.color.on_surface_variant
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        text: [card.entry.source === "workshop" ? qsTr("Steam Workshop")
                             : card.entry.source === "local" ? qsTr("Local") : card.entry.source,
                               list.versionText(card.entry)].filter(Boolean).join(" · ")
                    }
                    MD.Label {
                        Layout.fillWidth: true
                        visible: list.review
                        typescale: MD.Token.typescale.label_large
                        wrapMode: Text.Wrap
                        text: card.entry.enabled === false ? qsTr("Update (stays disabled)")
                              : card.entry.updating ? qsTr("Update") : qsTr("New")
                        color: MD.Token.color.primary
                    }
                }
                MD.Switch {
                    objectName: "modEnabled_" + card.entry.id
                    visible: !list.review
                    Accessible.name: qsTr("Enable %1").arg(card.entry.name)
                    checked: !!card.entry.enabled
                    onToggled: {
                        const requested = checked
                        checked = Qt.binding(() => !!card.entry.enabled)
                        list.manager.setEnabled(card.entry.id, requested)
                    }
                }
            }
            MD.Label {
                Layout.fillWidth: true
                Layout.topMargin: MD.Token.spacing.extra_small
                typescale: MD.Token.typescale.body_medium
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                text: qsTr("Destination: %1").arg(card.entry.target || qsTr("Game folder"))
                      + (list.review ? " · " + Qt.locale().formattedDataSize(card.entry.bytes || 0) : "")
                color: MD.Token.color.on_surface_variant
            }
            MD.Label {
                Layout.fillWidth: true
                visible: !!card.entry.dependencies?.length
                typescale: MD.Token.typescale.body_medium
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                text: qsTr("Requires: %1").arg((card.entry.dependencies || []).join(", "))
            }
            MD.Label {
                Layout.fillWidth: true
                visible: list.review && card.entry.replacements > 0
                wrapMode: Text.Wrap
                text: qsTr("Existing files to replace: %1").arg(card.entry.replacements || 0)
                color: MD.Token.color.error
            }
            Flow {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.extra_small
                MD.Button {
                    icon.name: card.shown ? MD.Token.icon.expand_less : MD.Token.icon.expand_more
                    text: card.shown ? qsTr("Hide files (%1)").arg(card.files.length)
                                     : qsTr("Show files (%1)").arg(card.files.length)
                    enabled: card.files.length > 0
                    mdState.type: MD.Enum.BtText
                    onClicked: card.shown = card.shown ? 0 : 10
                }
                MD.Button {
                    visible: card.shown > 0 && card.shown < card.files.length
                    text: qsTr("Show all")
                    mdState.type: MD.Enum.BtText
                    onClicked: card.shown = card.files.length
                }
                MD.Button {
                    visible: !list.review && ["workshop", "thunderstore", "nexus", "curseforge"].includes(card.entry.source)
                    icon.name: MD.Token.icon.update
                    text: qsTr("Check for updates")
                    mdState.type: MD.Enum.BtText
                    onClicked: list.checkRequested(card.entry)
                }
                MD.Button {
                    objectName: "modRemove_" + card.entry.id
                    visible: !list.review
                    icon.name: MD.Token.icon.delete
                    text: qsTr("Remove")
                    mdState.type: MD.Enum.BtText
                    onClicked: list.removeRequested(card.entry)
                }
            }
            MD.Label {
                Layout.fillWidth: true
                visible: card.shown > 0 && card.files.length > 0
                padding: MD.Token.spacing.medium
                background: Rectangle {
                    radius: MD.Token.shape.corner.medium
                    color: MD.Token.color.surface_container_high
                }
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                text: card.files.slice(0, card.shown).join("\n")
                typescale: MD.Token.typescale.body_small
                color: MD.Token.color.on_surface_variant
            }
        }
    }
}
