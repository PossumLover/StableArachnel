import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root

    required property var page
    required property int pageMargin

    property alias searchText: catalogSearch.text
    property bool syncingSearch: false

    function focusSearch() {
        catalogSearch.focusEditor()
    }

    implicitHeight: catalogStickyCol.implicitHeight + MD.Token.spacing.small

    Rectangle {
        anchors.fill: parent
        anchors.topMargin: -MD.Token.spacing.medium
        anchors.leftMargin: -pageMargin
        anchors.rightMargin: -pageMargin
        color: MD.Token.color.surface
    }

    ColumnLayout {
        id: catalogStickyCol
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        spacing: MD.Token.spacing.medium

        DisplayTitle {
            Layout.fillWidth: true
            text: qsTr("Browse")
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small

            LauncherSearchField {
                id: catalogSearch
                placeholderText: qsTr("Search games")
                Layout.fillWidth: true

                // Keep results in sync with the field. Enter used to be required, so
                // typing a new query over a failed search left "Found: 0" on screen.
                Timer {
                    id: searchDebounce
                    interval: 250
                    onTriggered: {
                        if (page.enabled && root.visible)
                            page.applyCatalogSearch(catalogSearch.text.trim())
                    }
                }

                onAccepted: {
                    searchDebounce.stop()
                    page.applyCatalogSearch(catalogSearch.text.trim())
                }
                onTextChanged: {
                    if (root.syncingSearch || !page.enabled || !root.visible)
                        return
                    if (!catalogSearch.text.length) {
                        searchDebounce.stop()
                        page.applyCatalogSearch("")
                        return
                    }
                    searchDebounce.restart()
                }

                Connections {
                    target: page
                    function onSearchQueryChanged() {
                        // A debounced search may commit while the user is between words.
                        if (catalogSearch.text.trim() === page.searchQuery)
                            return
                        // Avoid re-debounce when we push the committed query back.
                        searchDebounce.stop()
                        root.syncingSearch = true
                        catalogSearch.text = page.searchQuery
                        root.syncingSearch = false
                    }
                    function onEnabledChanged() {
                        if (!page.enabled)
                            searchDebounce.stop()
                    }
                }
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            opacity: CatalogFacade.catalogActiveFilterCount > 0 ? 1 : 0
            visible: opacity > 0.01
            enabled: CatalogFacade.catalogActiveFilterCount > 0

            Behavior on opacity {
                NumberAnimation {
                    duration: AppMotion.short
                    easing: AppMotion.emphasizedDecelerate
                }
            }

            MD.FilterChip {
                visible: CatalogFacade.catalogTypeFilter >= 0
                text: (page.typeFilterLabels[String(CatalogFacade.catalogTypeFilter)] || qsTr("Type"))
                      + " ×"
                checked: true
                onClicked: CatalogFacade.catalogTypeFilter = -1
            }

            MD.FilterChip {
                visible: CatalogFacade.catalogSizeFilter > 0
                text: (page.sizeFilterLabels[String(CatalogFacade.catalogSizeFilter)] || qsTr("Size"))
                      + " ×"
                checked: true
                onClicked: CatalogFacade.catalogSizeFilter = 0
            }

            MD.FilterChip {
                visible: CatalogFacade.catalogRecencyFilter > 0
                text: (page.recencyFilterLabels[String(CatalogFacade.catalogRecencyFilter)] || qsTr("Added"))
                      + " ×"
                checked: true
                onClicked: CatalogFacade.catalogRecencyFilter = 0
            }

            MD.FilterChip {
                visible: CatalogFacade.catalogHasAddonsFilter
                text: qsTr("Has add-ons") + " ×"
                checked: true
                onClicked: CatalogFacade.catalogHasAddonsFilter = false
            }

            MD.FilterChip {
                visible: CatalogFacade.catalogGenreFilter.length > 0
                text: CatalogFacade.catalogGenreLabel(CatalogFacade.catalogGenreFilter) + " ×"
                checked: true
                onClicked: CatalogFacade.catalogGenreFilter = ""
            }

            Repeater {
                model: Core.catalog.excludedGenres ?? []

                MD.FilterChip {
                    required property string modelData
                    text: qsTr("Excluded: %1").arg(CatalogFacade.catalogGenreLabel(modelData)) + " ×"
                    checked: true
                    checkable: false
                    onClicked: Core.catalog.excludedGenres = Array.from(Core.catalog.excludedGenres)
                            .filter(key => key !== modelData)
                }
            }

            MD.FilterChip {
                visible: CatalogFacade.catalogPlayModeFilter > 0
                text: (page.playModeFilterLabels[String(CatalogFacade.catalogPlayModeFilter)] || qsTr("Players"))
                      + " ×"
                checked: true
                onClicked: CatalogFacade.catalogPlayModeFilter = 0
            }

            Repeater {
                model: CatalogFacade.hiddenCatalogSourceIds

                MD.FilterChip {
                    required property string modelData
                    text: qsTr("Hidden: %1").arg(Core.sources.nameForId(modelData) || modelData) + " ×"
                    checked: true
                    onClicked: CatalogFacade.setCatalogSourceHidden(modelData, false)
                }
            }
        }
    }
}
