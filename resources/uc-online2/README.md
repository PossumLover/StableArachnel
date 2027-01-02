# UC-ONLINE2

Bundled from [v1.20.32](https://github.com/LukeWarmSodas/uc-online2/releases/tag/v1.20.32) at [`72c10a4a5328327a7c2ce1d61cbb5335af7bbcfe`](https://github.com/LukeWarmSodas/uc-online2/tree/72c10a4a5328327a7c2ce1d61cbb5335af7bbcfe). See [LICENSE.md](LICENSE.md).

Release archive SHA-256 is `7f8065b5f83defd5ad9ec125bc649c690fdbc5343653f43d8ba9d8172f750982`.

The upstream release includes the [lobby callback correction](https://github.com/LukeWarmSodas/uc-online2/commit/4b77a616011a03b19e1cad9268a2de88e13ad57d). Flock Around 1.2.27 was previously tested with the equivalent correction in v1.20.26.1 on Windows and Linux (Proton).

Sprout requests Spacewar (480) for multiplayer and keeps the original game ID in `ogAppId`.

For multiplayer Sprout configures UC-ONLINE2 to answer DLC ownership checks for all DLC

(`[DLC] UnlockAll=1`) and emulate peer-validated Steam auth tickets (`EmulateTicket=true`,

`PassthroughTicket=false`) so sessions do not reject tickets issued for Spacewar, while

leaving Steam ownership forcing off (`ForceOwnership=false`). The optional per-game DLC list

adds only installed and enabled Steam add-ons so games that enumerate DLC can see them;

`UnlockAll=1` continues to answer ownership queries for any DLC ID. Games that

enumerate their DLC through Steam still need explicit `[DLC]` entries, and publisher servers

that validate tickets or ownership server-side are unaffected. `GetStubbedLol` stays off.

Unrecognized configurations require review before launch.

For 64-bit games Sprout also bundles the upstream `EOS_custom.dll` plugin, deploys it to

`.sprout-uc-online2-plugins` beside the shipping executable, and reads optional `[EOS]` settings

from `union-crax.ini` (configured in **Game Settings → Compatibility → EOS_custom plugin

settings**). The release plugin includes the project's default Epic app, so EOS login works

with no setup. In EOS_custom plugin settings, confirm **Use my own Epic app** and

enter all five credentials to override the built-in app. Everyone must use the same

Epic app. Turning the override off keeps your saved credentials in Sprout and

removes them from the generated INI. `KeepGameApp` keeps the game's own app for

Device ID login. Sprout enables `NoPresence=1` by default for Far Far

West and StarRupture, whose EOS lobbies reject anonymous users with presence on. Set the

preferred layer in **Game Settings → Compatibility mode**. Selecting **Original files**

restores the previous Steam API files and removes the Sprout-installed plugin copies; a

replacement DLL you supplied is left in place.

`EOS_custom.dll` comes from the upstream release archive with the project's default

Epic app credentials baked in at release time. The credentials are recoverable from the DLL

and are shared by everyone using the default app. For 64-bit Unity IL2CPP games that use

Unity Gaming Services authentication, Sprout also deploys `unity_auth_bypass.dll` from the

same archive. It redirects UGS Steam sign-in to anonymous sign-in and requires no settings.

For Unity games that load `steam_api64.dll` from `<Game>_Data/Plugins/x86_64`, Sprout deploys

the archive's early overlay proxy as `version.dll` beside the executable so Steam's overlay

can hook the graphics swapchain before Unity initializes it.

For 64-bit Unity games that use Photon Realtime/PUN, Bolt, Fusion or Voice, Sprout deploys

`photon_universal.dll` from the same archive and writes the matching `[Realtime]` or

`[Fusion]` section to `union-crax.ini`. Point each Photon application's Custom Authentication

provider at `https://photon.lukewarmsodas.workers.dev` and uncheck rejection on failure.

Automatic Photon mode defaults to `[Realtime] LocalMode=1` for Realtime/PUN

(including Voice) and Bolt. Every player must use Local mode, which cannot

connect to older Photon Cloud configurations. Fusion continues to use Photon

applications. In Game Settings, select Cloud for Realtime/PUN to use shared

or custom App IDs, or Keep game app for pass-through (including

`[Bolt] KeepGameApp=1`). Saved custom App IDs survive switching to Local mode.

Existing automatic shared-app configurations migrate on the next launch;

explicit custom and pass-through preferences are retained. These options,

`[EOS] AnonAuth=1`, `[EOS] SteamAccounts=1` and

`[Settings] RealFriendGame=true` can be edited in Game Settings. SteamAccounts

defaults to enabled for 7 Days to Die (251570) and Absolum (1904480), including

existing installations at their next launch. Each game can opt out in EOS settings

or by setting `SteamAccounts=0` in the INI.

AnonAuth remains optional for games that require an Epic account login before

EOS Connect, such as Risk of Rain 2.

Sprout also recognizes a manually maintained `[Workshop]` section with an

optional `Folder=` path and numeric published-file IDs with optional names,

and preserves it when preparing a launch or editing other settings.

The matching v1.20.32 Workshop shim reads a `[Workshop]` section containing

numeric `<publishedFileId>=<optional title>` entries and an optional `Folder=`

path relative to the running executable. Each item lives in

`<Folder>/<publishedFileId>`. Sprout enables this for its existing Workshop

manager: enabled items are copied into `mods/workshop/<publishedFileId>` and the

configured folder points there from the directory containing `union-crax.ini`.

Optional sibling `<id>.ini` details (`[Item] Title=` and `Updated=`) and a

`<id>.preview` image support games that request item details and previews.

Steam subscriptions and the Steam Workshop content folder are no longer needed

after Sprout has downloaded the item. Enabling, updating, and removing a mod

updates this list; disabling keeps the verified cache for re-enabling. Manual

numeric Workshop entries and other INI settings are retained, while duplicate

or unrecognized settings stop the compatibility update for review.

Older `mods/workshop-<id>` payloads remain in the mod ledger; their verified,

enabled contents are copied into UC-ONLINE2's view rather than moved. A separate

SHA-256 export ledger prevents edited or unmanaged payload folders and sidecars

from being deleted. A removal only delists an edited export and leaves its

files available for recovery. Steam itself remains optional for UC-ONLINE2

multiplayer. This shim downloads no Workshop content: use Sprout's existing

curated search/download flow. See the [upstream Workshop documentation](https://github.com/LukeWarmSodas/uc-online2/tree/72c10a4a5328327a7c2ce1d61cbb5335af7bbcfe#steam-workshop).

| File | SHA-256 |

| --- | --- |

| `x86/steam_api.dll` | `2fda775ea775f90c73c7d2f0eaa342bafb8a8a254cb701062dd4524035f2ed18` |

| `x64/steam_api64.dll` | `d2169d121e399a0b6aead9bcee4aa929718b0d483e02512fda85cd1c15114cbd` |

| `plugins/EOS_custom.dll` | `2b4be04e9f86f82fe9d2b98706b5bbc4d74a56bbf5508c33a8b61d750307a9bb` |

| `plugins/unity_auth_bypass.dll` | `b505a9e09924f83f3557a794730613ffd580471b903d52cdfba87b28838dd8e3` |

| `plugins/photon_universal.dll` | `3d751dc2afdeae89fbf1350663d3c8b616d9ccca6d1165884b165ae55c8fc0db` |

| `plugins/overlay_proxy.dll` | `35446e74a7f6cac2546d4870e3622eecc957ee4825bc99966d2f5f23496b75ba` |
