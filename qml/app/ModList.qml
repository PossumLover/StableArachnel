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
        height: !list.review && list.count > 0 ? 32 : 0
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

    MD.Label {
        parent: list
        anchors.centerIn: parent
        visible: !list.count && !list.review && !list.manager.busy
        text: qsTr("No mods installed. Browse for mods or import a local package.")
        color: MD.Token.color.on_surface_variant
        width: parent.width
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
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
        color: MD.Token.color.surface_container

        ColumnLayout {
            id: details
            x: 16
            y: 12
            width: parent.width - 32
            spacing: MD.Token.spacing.extra_small
            RowLayout {
                Layout.fillWidth: true
                MD.Label {
                    Layout.fillWidth: true
                    typescale: MD.Token.typescale.title_medium
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    text: [card.entry.name || card.entry.id, list.versionText(card.entry),
                           card.entry.source === "workshop" ? "Steam Workshop" : card.entry.source].filter(Boolean).join(" · ")
                }
                MD.Label {
                    visible: list.review
                    text: card.entry.enabled === false ? qsTr("Update (stays disabled)")
                          : card.entry.updating ? qsTr("Update") : qsTr("New")
                    color: MD.Token.color.primary
                }
                MD.Button {
                    visible: !list.review && ["workshop", "thunderstore", "nexus", "curseforge"].includes(card.entry.source)
                    text: qsTr("Check for updates")
                    mdState.type: MD.Enum.BtText
                    onClicked: list.checkRequested(card.entry)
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
                MD.Button {
                    objectName: "modRemove_" + card.entry.id
                    visible: !list.review
                    text: qsTr("Remove")
                    mdState.type: MD.Enum.BtText
                    onClicked: list.removeRequested(card.entry)
                }
            }
            MD.Label {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                text: qsTr("Destination: %1").arg(card.entry.target || qsTr("Game folder"))
                      + (list.review ? " · " + Qt.locale().formattedDataSize(card.entry.bytes || 0) : "")
                color: MD.Token.color.on_surface_variant
            }
            MD.Label {
                Layout.fillWidth: true
                visible: !!card.entry.dependencies?.length
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                text: qsTr("Requires: %1").arg((card.entry.dependencies || []).join(", "))
            }
            MD.Label {
                Layout.fillWidth: true
                visible: list.review && card.entry.replacements > 0
                text: qsTr("Existing files to replace: %1").arg(card.entry.replacements || 0)
                color: MD.Token.color.error
            }
            RowLayout {
                MD.Button {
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
            }
            MD.Label {
                Layout.fillWidth: true
                visible: card.shown > 0
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                text: card.files.slice(0, card.shown).join("\n")
                typescale: MD.Token.typescale.body_small
                color: MD.Token.color.on_surface_variant
            }
        }
    }
}
