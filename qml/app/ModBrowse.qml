import QtQuick
import QtQuick.Layouts
import Qcm.Material as MD

ModForm {
    id: root
    required property var manager
    readonly property string provider: ["workshop", "thunderstore", "nexus", "curseforge"][providers.currentIndex] || "workshop"
    readonly property bool workshop: provider === "workshop"
    property bool searched: false

    function clearKey() {
        apiKey.text = ""
    }

    function reset() {
        providers.currentIndex = 0
        clearKey()
        slug.clear()
        query.clear()
        steamCmd.clear()
        library.clear()
        target.selection = ""
        settings.checked = false
        searched = false
        contentY = 0
    }

    function showWorkshop() {
        providers.currentIndex = 0
        query.clear()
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

    component Field: MD.TextField {
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        Accessible.name: placeholderText
        mdState.dense: true
        typescale: MD.Token.typescale.body_large
    }

    RowLayout {
        Layout.fillWidth: true
        MD.ComboBox {
            id: providers
            objectName: "modProvider"
            Accessible.name: qsTr("Provider")
            Layout.preferredWidth: 184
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
        Field {
            id: query
            objectName: "modQuery"
            placeholderText: root.workshop ? qsTr("Workshop link, ID or search terms") : qsTr("Mod name")
            onAccepted: root.search()
        }
        MD.Button {
            id: submit
            objectName: "modSearch"
            text: root.workshop && !query.text.trim() ? qsTr("List local") : qsTr("Search")
            enabled: (root.workshop || query.text.trim().length > 0) && slug.acceptableInput
            onClicked: root.search()
        }
    }
    RowLayout {
        Layout.fillWidth: true
        MD.Button {
            id: settings
            objectName: "modOptions"
            checkable: true
            text: checked ? qsTr("Hide options") : qsTr("Provider options")
            mdState.type: MD.Enum.BtText
        }
        Item { Layout.fillWidth: true }
        MD.Button {
            objectName: "modWorkshopLink"
            visible: root.workshop && /^[1-9]\d*$/.test(root.manager.appId)
            text: qsTr("Open Workshop in browser")
            mdState.type: MD.Enum.BtText
            onClicked: Qt.openUrlExternally("https://steamcommunity.com/app/" + root.manager.appId + "/workshop/")
        }
    }
    ColumnLayout {
        Layout.fillWidth: true
        visible: settings.checked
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
            visible: root.workshop
            placeholderText: qsTr("Installed SteamCMD executable path (optional)")
        }
        Field {
            id: library
            visible: root.workshop
            placeholderText: qsTr("Steam library path (optional)")
        }
    }
    ModTarget { id: target; targets: root.manager.targets }
    MD.Label {
        Layout.fillWidth: true
        visible: !root.searched || (!root.manager.busy && !results.count && !root.manager.failed)
        wrapMode: Text.Wrap
        color: MD.Token.color.on_surface_variant
        text: root.searched ? qsTr("No results found.")
                            : root.workshop ? qsTr("Paste a Workshop link or ID. Leave it blank to list local and cached items. Text search online requires a Steam Web API key.")
                                            : qsTr("Search this provider to find mods for your game.")
    }
    Repeater {
        id: results
        model: root.searched ? root.manager.results : []
        delegate: Rectangle {
            id: result
            required property var modelData
            required property int index
            readonly property var current: root.manager.installed.find(m => m.id === modelData.id)
            readonly property bool different: !!current && !!modelData.version && current.version !== modelData.version
            readonly property bool showImage: !!modelData.thumbnail && thumbnail.status !== Image.Error
            Layout.fillWidth: true
            implicitHeight: Math.max(info.implicitHeight, showImage ? 104 : 0) + 24
            color: MD.Token.color.surface_container
            radius: MD.Token.shape.corner.large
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
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    text: [result.modelData.name, root.workshop ? "" : result.modelData.version].filter(Boolean).join(" · ")
                }
                MD.Label {
                    Layout.fillWidth: true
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
                    visible: !!text
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: 4
                    elide: Text.ElideRight
                    text: result.modelData.summary || ""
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
                        mdState.type: MD.Enum.BtText
                        onClicked: Qt.openUrlExternally(result.modelData.url)
                    }
                    MD.Button {
                        objectName: "modFetch" + result.index
                        visible: !!result.modelData.downloadable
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
