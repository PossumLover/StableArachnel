import QtQuick
import QtQuick.Controls
import Qcm.Material as MD

MD.ComboBox {
    id: control
    required property bool hasOnlineFix
    required property bool hasSteamApi
    required property string installedMode
    signal modeRequested(string mode)

    Accessible.name: qsTranslate("GameSettingsSheet", "Compatibility mode")
    textRole: "label"
    valueRole: "value"
    implicitContentWidthPolicy: ComboBox.WidestText
    model: {
        if (installedMode.startsWith("refix")) {
            const label = installedMode === "refix-lan" ? "ReFix LAN"
                        : installedMode === "refix-mixed" ? "ReFix Mixed" : "ReFix"
            return [{ label: label, value: installedMode }]
        }
        const values = [{ label: qsTranslate("GameSettingsSheet", "Original files"), value: "original" }]
        if (hasOnlineFix || installedMode === "online-fix")
            values.push({ label: qsTranslate("GameSettingsSheet", "Online Fix"), value: "online-fix" })
        if (hasSteamApi || installedMode === "offline" || installedMode === "uc-online2") {
            values.push({ label: qsTranslate("GameSettingsSheet", "Offline Mode"), value: "offline" })
            values.push({ label: "UC-ONLINE2", value: "uc-online2" })
        }
        return values
    }

    function selectedIndex() {
        return control.model.findIndex(mode => mode.value === control.installedMode)
    }

    currentIndex: selectedIndex()
    onActivated: function(index) {
        if (index >= 0 && index < count)
            modeRequested(model[index].value)
        // A busy game or failed backup keeps the previous mode.
        currentIndex = Qt.binding(selectedIndex)
    }
}
