import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import Qcm.Material as MD

ModForm {
    id: root
    required property var manager
    readonly property string provider: ["workshop", "thunderstore", "nexus", "curseforge"][providers.currentIndex] || "workshop"
    readonly property bool workshop: provider === "workshop"
    property bool searched: false
    property string lastQuery: ""

    function clearKey() {
        apiKey.text = ""
    }

    function reset() {
        providers.currentIndex = 0
        clearKey()
        slug.clear()
        query.text = ""
        steamCmd.clear()
        library.clear()
        target.selection = ""
        settings.checked = false
        searched = false
        contentY = 0
    }

    function showWorkshop() {
        providers.currentIndex = 0
        query.text = ""
        settings.checked = false
        contentY = 0
        search()
    }

    function checkUpdate(entry) {
        providers.currentIndex = ["workshop", "thunderstore", "nexus", "curseforge"].indexOf(entry.source)
        query.text = workshop ? entry.sourceId : entry.name
        contentY = 0
        if (["nexus", "curseforge"].includes(provider) && !apiKey.text) {
            settings.checked = true
            return
        }
        search()
    }

    function search() {
        if (!submit.enabled)
            return
        settings.checked = false
        lastQuery = query.text.trim()
        searched = true
        manager.search(provider, query.text.trim(), {
            apiKey: apiKey.text.trim(),
            gameSlug: workshop ? "" : slug.text.trim(),
            steamCmd: workshop ? steamCmd.text.trim() : "",
            steamLibrary: workshop ? library.text.trim() : ""
        })
    }

    function safeLink(url) {
        return /^https:\/\/[a-z0-9.-]+(?::\d+)?(?:[/?#][^\s\\]*)?$/i.test(String(url))
    }

    component Field: AppTextField {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.preferredWidth: 320
        Accessible.name: placeholderText
    }

    ModCard {
        Layout.fillWidth: true
        implicitHeight: controls.implicitHeight + 2 * inset
        ColumnLayout {
            id: controls
            anchors.centerIn: parent
            width: parent.width - 2 * parent.inset
            spacing: MD.Token.spacing.medium_small
            RowLayout {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.small
                LauncherComboBox {
                    id: providers
                    objectName: "modProvider"
                    Accessible.name: qsTr("Provider")
                    model: ["Steam Workshop", "Thunderstore", "Nexus Mods", "CurseForge"]
                    onCurrentIndexChanged: {
                        if (apiKey) {
                            root.clearKey()
                            if (root.manager && root.manager.clearSearch)
                                root.manager.clearSearch()
                        }
                        if (slug)
                            slug.clear()
                        root.searched = false
                    }
                }
                Item { Layout.fillWidth: true }
                MD.Button {
                    objectName: "modWorkshopLink"
                    Accessible.name: qsTr("Open Workshop")
                    display: root.width < 590 ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                    visible: root.workshop && /^[1-9]\d*$/.test(root.manager.appId)
                    text: qsTr("Open Workshop")
                    icon.name: MD.Token.icon.open_in_new
                    mdState.type: MD.Enum.BtText
                    onClicked: Qt.openUrlExternally("https://steamcommunity.com/app/" + root.manager.appId + "/workshop/")
                }
                MD.Button {
                    id: settings
                    objectName: "modOptions"
                    checkable: true
                    text: qsTr("Options")
                    icon.name: MD.Token.icon.tune
                    mdState.type: checked ? MD.Enum.BtFilledTonal : MD.Enum.BtText
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: MD.Token.spacing.small
                LauncherSearchField {
                    id: query
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    objectName: "modQuery"
                    placeholderText: root.workshop ? qsTr("Paste a Workshop link or item ID") : qsTr("Mod name")
                    onAccepted: root.search()
                }
                MD.Button {
                    id: submit
                    objectName: "modSearch"
                    text: root.workshop && !query.text.trim() ? qsTr("List local") : qsTr("Search")
                    icon.name: root.workshop && !query.text.trim() ? MD.Token.icon.folder_open : MD.Token.icon.search
                    mdState.type: MD.Enum.BtFilled
                    enabled: (root.workshop || query.text.trim().length > 0) && slug.acceptableInput
                    onClicked: root.search()
                }
            }
            GridLayout {
                id: options
                objectName: "modOptionsGrid"
                visible: settings.checked
                Layout.fillWidth: true
                columns: controls.width >= 720 ? 2 : 1
                uniformCellWidths: true
                columnSpacing: MD.Token.spacing.medium
                rowSpacing: MD.Token.spacing.medium_small
                ModTarget { id: target; targets: root.manager.targets }
                Field {
                    id: apiKey
                    objectName: "modApiKey"
                    placeholderText: qsTr("API key (not saved)")
                    echoMode: TextInput.Password
                    inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                }
                Field {
                    id: slug
                    visible: !root.workshop
                    placeholderText: root.provider === "curseforge" ? qsTr("Numeric game ID (optional)")
                                                                  : qsTr("Game slug (optional)")
                    validator: RegularExpressionValidator {
                        regularExpression: root.provider === "curseforge" ? /^\d*$/ : /.*/
                    }
                }
                Field {
                    id: steamCmd
                    objectName: "modSteamCmd"
                    visible: root.workshop
                    placeholderText: qsTr("SteamCMD path (automatic by default)")
                }
                Field {
                    id: library
                    objectName: "modSteamLibrary"
                    visible: root.workshop
                    placeholderText: qsTr("Steam library path (optional)")
                }
            }
        }
    }
    ModCard {
        Layout.fillWidth: true
        visible: !root.manager.busy && (!root.searched || !results.count)
        implicitHeight: guide.implicitHeight + 2 * inset
        ColumnLayout {
            id: guide
            anchors.centerIn: parent
            width: Math.min(parent.width - 48, 520)
            spacing: MD.Token.spacing.small
            MD.Icon {
                Layout.alignment: Qt.AlignHCenter
                name: root.workshop ? MD.Token.icon.link : MD.Token.icon.search
                size: 32
                color: MD.Token.color.primary
            }
            MD.Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                typescale: MD.Token.typescale.title_medium
                font.weight: Font.DemiBold
                text: root.searched && (root.lastQuery || !root.workshop) ? qsTr("No results found") : root.workshop ? qsTr("Add a Workshop mod") : qsTr("Find a mod")
            }
            MD.Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                typescale: MD.Token.typescale.body_medium
                color: MD.Token.color.on_surface_variant
                text: root.workshop ? qsTr("Open Workshop, copy an item link and paste it above. Sprout sets up SteamCMD when needed.")
                      : root.provider === "thunderstore" ? qsTr("Search by mod name. You can change the game in Options.")
                      : qsTr("Enter your API key in Options, then search by mod name.")
            }
            MD.Label {
                visible: root.workshop
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: MD.Token.color.on_surface_variant
                typescale: MD.Token.typescale.body_medium
                text: qsTr("List local finds Steam subscriptions and cached mods. Only online text search needs an API key.")
            }
        }
    }
    RowLayout {
        visible: root.searched && results.count > 0
        Layout.fillWidth: true
        MD.Label {
            Layout.fillWidth: true
            typescale: MD.Token.typescale.title_medium
            text: root.workshop && !root.lastQuery ? qsTr("Local mods (%1)").arg(results.count)
                                                   : qsTr("Results (%1)").arg(results.count)
        }
        MD.Button {
            visible: root.workshop && !!root.lastQuery
            text: qsTr("List local")
            mdState.type: MD.Enum.BtText
            icon.name: MD.Token.icon.folder_open
            onClicked: root.showWorkshop()
        }
    }
    Repeater {
        id: results
        model: root.searched ? root.manager.results : []
        delegate: ModCard {
            id: result
            required property var modelData
            required property int index
            readonly property var current: root.manager.installed.find(m => m.id === modelData.id)
            readonly property bool different: !!current && !!modelData.version && current.version !== modelData.version
            readonly property bool showImage: !!modelData.thumbnail && thumbnail.status !== Image.Error
            Layout.fillWidth: true
            implicitHeight: Math.max(info.implicitHeight, showImage ? 104 : 0) + 24
            Image {
                id: thumbnail
                visible: result.showImage
                x: 16
                y: 12
                width: 104
                height: 104
                sourceSize.width: 208
                sourceSize.height: 208
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                source: result.modelData.thumbnail || ""
            }
            ColumnLayout {
                id: info
                x: result.showImage ? 136 : 16
                y: 12
                width: parent.width - x - 16
                MD.Label {
                    Layout.fillWidth: true
                    typescale: MD.Token.typescale.title_medium
                    font.weight: Font.DemiBold
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    text: [result.modelData.name, root.workshop ? "" : result.modelData.version].filter(Boolean).join(" · ")
                }
                MD.Label {
                    Layout.fillWidth: true
                    typescale: MD.Token.typescale.body_small
                    visible: text.length > 0
                    color: MD.Token.color.primary
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    text: [result.current ? (result.different ? qsTr("Different version available") : qsTr("Installed")) : "",
                           result.modelData.installed ? qsTr("Steam library") : "",
                           result.modelData.cached ? qsTr("Cached") : "",
                           result.modelData.size > 0 ? Qt.locale().formattedDataSize(result.modelData.size) : ""
                          ].filter(Boolean).join(" · ")
                }
                MD.Label {
                    Layout.fillWidth: true
                    typescale: MD.Token.typescale.body_medium
                    visible: !!text
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    text: (result.modelData.summary || "").replace(/\s+/g, " ").trim()
                    color: MD.Token.color.on_surface_variant
                }
                MD.Label {
                    Layout.fillWidth: true
                    visible: !!result.modelData.dependencies?.length
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    text: qsTr("Requires: %1").arg((result.modelData.dependencies || []).join(", "))
                }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    MD.Button {
                        visible: root.safeLink(result.modelData.url)
                        text: qsTr("Open page")
                        icon.name: MD.Token.icon.open_in_new
                        mdState.type: MD.Enum.BtText
                        onClicked: Qt.openUrlExternally(result.modelData.url)
                    }
                    MD.Button {
                        objectName: "modFetch" + result.index
                        visible: !!result.modelData.downloadable
                        icon.name: result.modelData.cached || result.modelData.installed ? MD.Token.icon.extension : MD.Token.icon.download
                        text: result.different ? qsTr("Review update")
                              : result.modelData.cached || result.modelData.installed ? qsTr("Review installation")
                              : qsTr("Download for review")
                        mdState.type: MD.Enum.BtFilledTonal
                        onClicked: root.manager.fetch(result.index, target.key)
                    }
                }
            }
        }
    }
}
