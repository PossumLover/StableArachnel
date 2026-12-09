import QtQuick

SuggestionOverlayCard {
    id: root

    required property var social
    signal detailsRequested(string gameId, bool fromCatalog)

    // Driven purely from FriendsModel roles (suggestedGameId/title/suggestedAt), so it doesn't
    // depend on C++ Q_PROPERTY changes being reflected in the running binary.
    property string suggestionOverlayFriend: ""
    property string suggestionOverlayGameId: ""
    property string suggestionOverlayGameTitle: ""
    property string suggestionOverlayCoverUrl: ""
    property string suggestionOverlaySuggestedAt: ""
    property string suggestionOverlayConsumedAt: ""
    property string suggestionOverlayConsumedKey: ""
    property bool suggestionOverlayPrimed: false

    function suggestionOverlayKey(friendName, gameId, gameTitle, suggestedAt) {
        return [friendName || "", gameId || "", gameTitle || "", suggestedAt || ""].join("|")
    }

    function clearSuggestionOverlay() {
        suggestionOverlayFriend = ""
        suggestionOverlayGameId = ""
        suggestionOverlayGameTitle = ""
        suggestionOverlayCoverUrl = ""
        suggestionOverlaySuggestedAt = ""
    }

    function consumeCurrentSuggestion() {
        suggestionOverlayConsumedAt = suggestionOverlaySuggestedAt
        suggestionOverlayConsumedKey = suggestionOverlayKey(suggestionOverlayFriend,
                                                            suggestionOverlayGameId,
                                                            suggestionOverlayGameTitle,
                                                            suggestionOverlaySuggestedAt)
        clearSuggestionOverlay()
    }

    function updateSuggestionOverlay() {
        const model = root.social && root.social.friends
        const count = model ? model.count : 0
        if (!count || count <= 0) {
            clearSuggestionOverlay()
            return
        }

        let chosen = null
        for (let i = 0; i < count; ++i) {
            const row = model.get ? model.get(i)
                                   : (model.friendInfo ? model.friendInfo(i) : null)
            if (!row)
                continue
            const gid = (row.suggestedGameId || "").toString()
            if (gid.length) {
                chosen = row
                break
            }
        }
        if (!chosen) {
            clearSuggestionOverlay()
            return
        }

        const nextSuggestedAt = (chosen.suggestedAt || "").toString()
        const nextKey = suggestionOverlayKey((chosen.friendId || chosen.publicKey || chosen.nickname || "").toString(),
                                             (chosen.suggestedGameId || "").toString(),
                                             (chosen.suggestedGameTitle || "").toString(),
                                             nextSuggestedAt)

        if (!suggestionOverlayPrimed) {
            suggestionOverlayPrimed = true
            // Stale suggestions from a previous session stay silent. Fresh ones
            // (e.g. friend suggested while you were offline) still show once.
            if (nextSuggestedAt.length) {
                const ageMs = Date.now() - Date.parse(nextSuggestedAt)
                if (Number.isNaN(ageMs) || ageMs > 15 * 60 * 1000) {
                    suggestionOverlayConsumedAt = nextSuggestedAt
                    suggestionOverlayConsumedKey = nextKey
                    clearSuggestionOverlay()
                    return
                }
            }
        }

        if ((nextSuggestedAt.length && nextSuggestedAt === suggestionOverlayConsumedAt)
            || (nextKey.length && nextKey === suggestionOverlayConsumedKey)) {
            return
        }

        suggestionOverlayFriend = (chosen.nickname || "").toString()
        suggestionOverlayGameId = (chosen.suggestedGameId || "").toString()
        suggestionOverlayGameTitle = (chosen.suggestedGameTitle || chosen.suggestedGameId || "").toString()
        suggestionOverlayCoverUrl = (chosen.suggestedCoverUrl || chosen.currentGameCoverUrl || "").toString()
        suggestionOverlaySuggestedAt = nextSuggestedAt

        if ((suggestionOverlayGameId || "").length)
            suggestionDismissTimer.restart()
    }

    Connections {
        target: root.social
        function onFriendsChanged() { updateSuggestionOverlay() }
    }

    Connections {
        target: root.social && root.social.friends
        function onCountChanged() { updateSuggestionOverlay() }
    }

    Timer {
        id: suggestionDismissTimer
        interval: 9000
        repeat: false
        onTriggered: {
            consumeCurrentSuggestion()
        }
    }

    friendName: suggestionOverlayFriend
    gameId: suggestionOverlayGameId
    gameTitle: suggestionOverlayGameTitle
    fallbackCoverUrl: suggestionOverlayCoverUrl
    onOpenRequested: function (gameId) {
        suggestionDismissTimer.stop()
        consumeCurrentSuggestion()
        root.detailsRequested(gameId, true)
    }
    onDismissed: {
        suggestionDismissTimer.stop()
        consumeCurrentSuggestion()
    }
}
