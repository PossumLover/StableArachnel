function create(name, parent, properties) {
    const component = Qt.createComponent(Qt.resolvedUrl(name + ".qml"))
    if (component.status !== Component.Ready)
        throw new Error(component.errorString())
    const object = component.createObject(parent, properties)
    if (!object)
        throw new Error(component.errorString())
    return object
}

function createNavigation(parent, stack) {
    return create("AppNavigation", parent, { navigator: stack })
}

function createInstall(parent, core, installFacade, stack, proton) {
    return create("CatalogInstallFlow", parent, { core: core, installFacade: installFacade, navigator: stack, protonDialog: proton })
}

function createSuggestion(parent, social) {
    return create("FriendSuggestionOverlay", parent, { social: social })
}

function createMainPages(parent, window, navigation) {
    return create("MainPages", parent, { window: window, navigation: navigation || window, peekLeftEdge: 80 })
}
