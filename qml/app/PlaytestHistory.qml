import QtCore

Settings {
    id: history
    category: "compatibility"
    property string playtests: "{}"

    function readResults() {
        try {
            const data = JSON.parse(history.playtests)
            if (data && typeof data === "object" && !Array.isArray(data))
                return data
        } catch (e) {}
        return ({})
    }

    function record(key, result) {
        const updated = readResults()
        if (result) updated[key] = result
        else delete updated[key]
        history.playtests = JSON.stringify(updated)
        // Automatic selection reads the same preference from C++ on Play.
        history.setValue("playtests", history.playtests)
        history.sync()
    }
}
