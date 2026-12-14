# BlueStar comparison and implementation scorecard

Source review of [BlueStar main at b3296f7](https://github.com/Coronitaa/BlueStar/tree/b3296f766605984c02774b85d73d494b593872b6) via read-only `gh api` and [Sprout at 4034efb](https://github.com/PossumLover/StableArachnel/tree/4034efb5a89f31065ebecaba606e267bd5757759). BlueStar UI evidence is from its Windows app. The timings are configured delays. I did not benchmark either app.

Scores measure the incremental value to Sprout. A 1 represents a marginal improvement and a 5 fills a significant gap. This branch implements every item rated 2.5 or higher.

## Implemented

### Workshop and managed mods (5/5)

The [BlueStar mod workflow](https://github.com/Coronitaa/BlueStar#readme) puts discovery, installation and removal in one place. Sprout now has a [per-game manager](../qml/app/ModManagerDialog.qml), [Workshop downloads and library import](../src/core/mods/mod_workshop.cpp), [other providers](../src/core/mods/mod_providers.cpp), [transactional file management](../src/core/mods/mod_store.cpp) and [modpacks](../src/core/mods/mod_packs.cpp). See the [guide](mods.md) for provider requirements, the manual loader step and a Teardown test.

### 1. Keep manual scans responsive — 4.5/5

[BlueStar’s import flow](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/ViewModels/LibraryViewModel.cs#L1139-L1171) awaits discovery and distinguishes scanning, no matches and errors. Sprout’s [Storage button](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/qml/settings/SettingsStoragePage.qml#L133-L141) calls a [synchronous facade](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/src/core/library/library_facade_ops.cpp#L177-L190) that [enumerates directories before returning](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/src/core/library/library_controller.cpp#L1165-L1206). Slow storage can therefore delay UI input.

The [manual scan](../src/core/library/library_facade_ops.cpp) runs off the UI thread, prevents overlapping scans and reports additions, skipped games and inaccessible locations. This keeps the interface responsive during enumeration.

### 2. Recover library metadata from a known-good copy — 4/5

[BlueStar reads each instance separately](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.Infrastructure/Instance/InstanceManager.cs#L119-L165), so a JSON or I/O error in one record need not hide the rest. Sprout [loads one array](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/src/core/library/library_store.cpp#L191-L205) and [retries failed atomic saves](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/src/core/library/library_store.cpp#L290-L300). Its [JSON reader](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/src/core/util/atomic_json.h#L26-L49) attempts to preserve malformed input but treats blank content as an empty array. A corrupt copy helps diagnosis, not recovery.

[Library recovery](../src/core/library/library_recovery.cpp) keeps a validated previous generation, distinguishes an empty array from a broken file, and offers a dated backup with a game count. This covers library metadata only.

### 3. Explain how to add games already on disk — 3.5/5

[BlueStar Home](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/Views/HomeView.xaml#L131-L215) lists import sources with descriptions. its [Steam dialog](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/Views/ImportModalsOverlay.xaml#L88-L128) explicitly flags duplicates. Sprout’s [empty library](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/qml/app/LibraryEmptyState.qml#L94-L155) guides users through Source → Browse → Library. The [storage scan](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/src/core/library/library_controller.cpp#L1192-L1213) skips known paths and IDs and requires an install marker.

The [shortcuts dialog](../qml/app/ExternalGamesDialog.qml) separates managed installs and Steam shortcuts. Users see skipped duplicates and explicitly select which shortcuts to add.

### 4. Let catalog users exclude genres — 3/5

[BlueStar’s tag controls](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/Views/BrowseView.xaml#L31-L35) support neutral, include and exclude. [The query carries excluded IDs](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/ViewModels/BrowseViewModel.cs#L1109-L1123). Sprout’s [row predicate](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/src/core/catalog/catalog_filter_service.cpp#L121-L129) combines several filters but only tests a positive genre bit.

The [catalog filter](../src/core/catalog/catalog_filter_service.cpp) combines genre inclusion with removable exclusions. Selecting Action and excluding Horror hides games tagged with both. An exclusion alone keeps untagged games.

### 5. Show recent download activity — 2.5/5

[BlueStar’s download view](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/Views/DownloadsView.xaml#L60-L62) includes a graph with [60 network/write samples](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/Controls/SteamDownloadGraphControl.xaml.cs#L15-L36). Sprout already presents [transfer details and ETA](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/qml/components/DownloadJobCard.qml#L263-L283) and [queue counts](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/qml/app/DownloadsPage.qml#L125-L143).

The [transfer graph](../qml/components/TransferHistory.qml) keeps a bounded history on the Downloads page. Users can distinguish a brief dip from sustained inactivity while retaining numeric speed and ETA.

## Below threshold

### Adding a separate downloader engine (2/5)

[DepotDownloaderMod](https://github.com/Coronitaa/DepotDownloaderMod) adds a separate SteamKit-based toolchain. Sprout can already use public file URLs, an installed SteamCMD and local Steam subscriptions. A separate engine would need packaging and maintenance on every platform. The remaining gap is convenience for items without direct URLs, especially when SteamCMD is unavailable.

### 6. Catalog search responsiveness — 1/5 · parity

[BlueStar cancels superseded searches after input changes](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/ViewModels/BrowseViewModel.cs#L2381-L2408) with a 450 ms debounce. [Sprout restarts a 250 ms timer](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/qml/components/CatalogStickyToolbar.qml#L50-L74) and applies Enter or clear immediately. Both coalesce typing. The delays alone establish no end-to-end performance advantage. Retain Sprout’s behavior.

### 7. Workshop organization — 2/5 · embedded browser

BlueStar groups a [conditional Workshop card and folder action](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/Views/InstanceDetailView.xaml#L2179-L2227) with an [embedded browser and manual input](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/Views/WorkshopBrowserPanel.xaml#L139-L194). Sprout’s [manager](../qml/app/ModManagerDialog.qml) groups Installed, Browse, Import and Modpacks with a conditional Workshop shortcut. Its [provider view](../qml/app/ModBrowse.qml) offers link/ID/search, local listing guidance and an external page action.

The shared provider layout already addresses navigation. An embedded Windows web view offers little additional value for a cross-platform Qt interface. Keep the current organization.

### 8. ReFix status — 2/5 · different management model

[BlueStar’s update banner](https://github.com/Coronitaa/BlueStar/blob/b3296f766605984c02774b85d73d494b593872b6/src/BlueStar.App/Views/InstanceDetailView.xaml#L3363-L3398) compares global and instance versions. Sprout [labels the detected mode](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/qml/app/CompatibilitySelector.qml#L26-L32), [shows issues and a recheck action](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/qml/app/ReFixPanel.qml#L23-L48), and [explains paused updates](https://github.com/PossumLover/StableArachnel/blob/4034efb5a89f31065ebecaba606e267bd5757759/qml/app/GameSettingsSheet.qml#L588-L598). The panel receives mode and issue information only. Keep the external-management status. A version banner would need reliable version data first.
