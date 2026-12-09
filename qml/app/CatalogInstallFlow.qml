import QtQuick
import Arachnel.Core

Item {
    id: root

    required property var installFacade
    required property var core
    required property var navigator
    required property var protonDialog
    property alias locationSheet: installLocationSheet
    property alias addonSheet: installAddonSheet
    property alias sourceSheet: installSourceSheet

    function addonIdsForInstall(addonIds) {
        const out = []
        if (!addonIds)
            return out
        const len = addonIds.length !== undefined ? addonIds.length : 0
        for (let i = 0; i < len; ++i) {
            const id = String(addonIds[i] || "").trim()
            if (id.length)
                out.push(id)
        }
        return out
    }

    function beginCatalogInstall(entryId, libraryId, addonIds, sourceId) {
        if (core.needsProtonOnPlatform() && !core.protonReady) {
            protonDialog.open()
            return
        }
        const sid = sourceId || ""
        if (sid.length)
            installFacade.installCatalogEntryFromSource(entryId, sid, libraryId || "",
                                               root.addonIdsForInstall(addonIds))
        else
            installFacade.installCatalogEntry(entryId, libraryId || "", root.addonIdsForInstall(addonIds))
    }

    function sourceChosen(entryId, offerEntryId, sourceId, title) {
        const page = navigator.currentItem
        if (page && typeof page.afterSourceSelected === "function") {
            page.afterSourceSelected(offerEntryId, sourceId)
            return
        }
        // Fallback when details page is not current (should be rare).
        if (installFacade.needsInstallLocationChoice())
            installLocationSheet.openForEntry(offerEntryId || entryId, title, [], false,
                                              sourceId || "")
        else
            installFacade.installCatalogEntryFromSource(entryId, sourceId, "", [])
    }

    function addonsConfirmed(entryId, title, selectedAddonIds) {
        const page = navigator.currentItem
        if (page && typeof page.afterAddonsSelected === "function")
            page.afterAddonsSelected(selectedAddonIds)
        else if (installFacade.needsInstallLocationChoice()) {
            const catalogAddons = core.catalog.addonsFor(entryId)
            const fromPicker = (selectedAddonIds && selectedAddonIds.length > 0)
                               || (catalogAddons && catalogAddons.length > 0)
            const details = CatalogFacade.entryDetails(entryId)
            installLocationSheet.openForEntry(entryId, title, selectedAddonIds, fromPicker,
                                              details.sourceId || "")
        } else
            root.beginCatalogInstall(entryId, "", selectedAddonIds)
    }

    function openInstallPicker(entryId, title, selectedAddonIds, sourceId) {
        const catalogAddons = core.catalog.addonsFor(entryId)
        const fromPicker = (selectedAddonIds && selectedAddonIds.length > 0)
                           || (catalogAddons && catalogAddons.length > 0)
        installLocationSheet.openForEntry(entryId, title, selectedAddonIds, fromPicker,
                                          sourceId || "")
    }
    Loader {
        id: installLocationSheet
        anchors.fill: parent
        active: false
        sourceComponent: Component {
            InstallLocationSheet {
                anchors.fill: parent
                installEntry: function (entryId, libraryId, addonIds, sourceId) {
                    root.beginCatalogInstall(entryId, libraryId, addonIds, sourceId)
                }
                onBackToAddons: function (entryId, title, selectedAddonIds) {
                    installAddonSheet.openForEntry(entryId, title)
                }
            }
        }
        function openForEntry(entryId, title, selectedAddonIds, fromPicker, sourceId) {
            active = true
            item.openForEntry(entryId, title, selectedAddonIds, fromPicker, sourceId)
        }
    }

    InstallSourceSheet {
        id: installSourceSheet
        anchors.fill: parent
        onSourceChosen: function (entryId, offerEntryId, sourceId, title) {
            root.sourceChosen(entryId, offerEntryId, sourceId, title)
        }
    }

    Loader {
        id: installAddonSheet
        anchors.fill: parent
        active: false
        sourceComponent: Component {
            InstallAddonSelectionSheet {
                anchors.fill: parent
                onConfirmed: function (entryId, title, selectedAddonIds) {
                    root.addonsConfirmed(entryId, title, selectedAddonIds)
                }
            }
        }
        function openForEntry(entryId, title) {
            active = true
            item.openForEntry(entryId, title)
        }
    }

}
