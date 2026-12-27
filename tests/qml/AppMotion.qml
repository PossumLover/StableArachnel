pragma Singleton
import QtQml

QtObject {
    readonly property bool reduceMotion: true
    readonly property int short: 0
    readonly property int medium: 0
    readonly property int quick: 0
    readonly property var standard: Easing.Linear
    readonly property var standardDecelerate: Easing.OutCubic
    function scaled(ms) { return 0 }
    readonly property var emphasizedDecelerate: Easing.OutCubic
}
