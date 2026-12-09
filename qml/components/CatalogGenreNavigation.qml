import QtQml
import Arachnel.Core 1.0

QtObject {
    readonly property var ranked: Array.from(CatalogFacade.availableCatalogGenres)
    readonly property int total: CatalogFacade.catalogGenreCounts[""] ?? -1
    readonly property int threshold: total < 25 ? 1 : Math.max(3, Math.min(25, Math.ceil(total / 1000)))
    readonly property var primary: ranked.filter(key => CatalogFacade.catalogGenreCounts[key] >= threshold
                                                        || key === CatalogFacade.catalogGenreFilter)
    function withSelection(keys) {
        const current = CatalogFacade.catalogGenreFilter
        return current && !keys.includes(current) ? keys.concat([current]) : keys
    }
}
