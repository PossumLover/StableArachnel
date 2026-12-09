# External services

Every outside host Sprout talks to, what uses it, and what users see when it is down.
None of these are needed to launch installed games. Keep this list current when adding a
host: it is the first place to look when a feature quietly stops working.

| Host | Used for | Code | When it is down |
|---|---|---|---|
| `store.steampowered.com` | Game search, descriptions, screenshots, trailers; "Open Steam page" | `catalog/game_metadata_service*.cpp`, `library/library_controller.cpp` | Details show only what the catalog and the local metadata cache have. |
| `api.steampowered.com` | Store asset lookup by app id; content ratings | `catalog/game_metadata_service_network.cpp`, `catalog/content_rating_store.cpp` | Covers fall back to the Steam CDN URLs; no content rating badges. |
| `api.steamcmd.net` | Depot (install) sizes when no size relay is set | `catalog/game_metadata_service_network.cpp` | Size labels stay empty. |
| `ryuu.badkiko.ru` | Default size relay (`/v1/app/<id>/size`) | `facade/core_wiring_services.cpp` | Same as above. |
| `cdn.akamai.steamstatic.com`, `cdn.cloudflare.steamstatic.com` | Cover, hero and header art; Steam shortcut artwork | `catalog/catalog_cover_coordinator.cpp`, `catalog/catalog_facade_query.cpp`, `platform/steam_shortcut_service.cpp` | Cards keep any cover already on disk, otherwise show the placeholder. Failed URLs are remembered and retried later. |
| `discover.badkiko.ru` | Discover feed shelves; share links (`/open/game/<id>`) | `catalog/catalog_discovery_service.cpp`, `facade/share_facade.cpp` | Discover fills with random catalog games instead. Share links do not open. |
| `hydra-api-us-east-1.losbroxas.org` | Achievement names, descriptions and icons | `library/achievement_service.cpp` | Achievements panel shows an error; local unlocks are still read. Retries after 5 minutes. |
| `api.hydralibrary.com` | Hydra library source directory (Settings) | `catalog/hydra_library_directory.cpp` | The settings page shows the error. |
| `relay.badkiko.ru` | Friends: presence, invites | `social/*` | Friends page shows the relay error; the relay URL can be changed in Friends settings. |
| `api.torbox.app` | TorBox debrid downloads and cache checks | `jobs/torbox_download_session.cpp`, `settings/settings_store_debrid.cpp` | The download fails with the TorBox error and can be retried. |
| `api.github.com`, `github.com`, `raw.githubusercontent.com` | App updates, plugin store, Proton-GE releases, Steamless | `settings/app_updater.cpp`, `plugins/plugin_catalog_service.cpp`, `runtime/proton_manager_download.cpp`, `install/steamless_service.cpp` | Each shows its own error: update status text, plugin store message, "Proton-GE download failed" notice, Steamless step error. |
| `freetp.org` | "Visit source website" link for the FreeTP source | `catalog/catalog_facade_presentation.cpp` | Only the link is affected. |

Catalog sources and plugins bring their own hosts (feed URLs, download mirrors); those are
configured by the user or the plugin, not listed here.

All paths are under `src/core/`.
