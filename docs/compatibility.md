# Choosing a compatibility mode

Open an installed game in Sprout and go to **Game settings → Compatibility mode**. Close the game and wait for downloads and verification to finish before switching.

| Mode | What Sprout does |
| --- | --- |
| Automatic | Chooses an available mode on Play and shows the reason in Game settings. |
| Original files | Restores the previous Steam API files and switches off Online Fix. |
| Online Fix | Enables the existing Online Fix package. This option appears only when Sprout detects one. |
| Offline Mode | Uses the offline DLL or a custom offline DLL you select. |
| ReFix | Detects a separately installed ReFix LAN or Mixed setup and launches the selected Windows Steam game. |
| UC-ONLINE2 | Uses the bundled Steam API DLL matching the Windows game, with Spacewar (480) for multiplayer, all DLC ownership answers and local saves. |

## Multiplayer recommendations

In **Game settings → Compatibility**, **My multiplayer test** records your result for the selected mode on this computer. Choose **Worked** after joining or hosting successfully, **Failed** if the connection failed, or **Untested** to clear the result. A server list alone does not confirm that joining works. Results are local, grouped by Steam App ID, operating system and mode. Retest after updates and reset any stale results.

**Automatic** is the default for eligible, unplayed Windows Steam games with original files or an active Online Fix package. Existing manual choices, past sessions, Offline Mode and managed UC installations keep their settings. Choose **Automatic** to opt in on an existing game. **Active** shows the installed mode. **Next launch** shows what Sprout will apply when you press Play. Choose a specific mode to pin it, even when it already matches the automatic choice.

Sprout prioritizes your successful results and skips failed ones. It then checks the 64-bit playtest reports below. Sprout combines library and catalog tags with cached Steam categories for the same app ID, even if the titles differ. Single-player-only games without conflicting multiplayer indicators prefer Offline Mode even when OnlineFix is bundled. This requires a matching Steam API library beside the executable or a single matching library elsewhere. Steamworks alone can provide achievements. Co-op, multiplayer, Photon and other detected network services rule out automatic single-player detection. Missing metadata alone does not establish single-player support.

For other games, Sprout prefers UC-ONLINE2 with a matching Steam API library beside the executable or a single match elsewhere, then an installed Online Fix package, then Original files. If every usable choice has failed, choose manually or reset a result. A one-off alternate executable skips automatic setup. Sprout leaves ReFix installations alone. Selecting Automatic applies the current choice immediately. Changing a test result updates the choice for the next launch.

Choose **Offline Mode** manually to select a custom DLL. Use **Original files** for ReFix setup. The launch log offers troubleshooting steps and a shortcut to game settings. A launch error never marks a multiplayer test as failed.

| Windows test on rc.2 | Multiplayer | Steam overlay |
| --- | --- | --- |
| Invokyr | Joined a lobby | Unconfirmed |
| Enshrouded | Listed servers, joining unconfirmed | Worked |

## Using UC-ONLINE2

1. Check **Launch → Executable**. Select the program that runs the game. Some games start a separate launcher first. For Unreal games, look for the game executable in the game's `Binaries/Win64` folder.
2. Select **UC-ONLINE2**. Sprout disables the existing Online Fix overlay and backs up the Steam API DLL, the Steam app ID file and any existing `union-crax.ini`.
3. Launch the game from Sprout. If Steam is closed, Sprout starts it and waits up to 30 seconds for the client to appear. Sign in with the account that owns the game. If Steam is still updating or signing in when the wait ends, finish that step and press Play again.

A game can still reject the launch after Steam starts. In Windows testing with rc.5, Valheim reported an invalid app ID and Far Far West requested a relaunch through Steam. Both launched with their installed Online Fix packages. Core Keeper and Teardown launched with UC-ONLINE2 and showed the overlay. These observations cover startup only.

Flock Around 1.2.27 was tested with the UC-ONLINE2 v1.20.26 lobby callback correction on a Windows host and a Linux client using Proton. Both players joined the same private lobby and played together for approximately 35 minutes. The uncorrected DLL could create a lobby but failed to generate a lobby code. These results apply to the tested game build and compatibility mode.

If joining a lobby succeeds but the game remains on its loading screen, close the game and fully exit Steam on the affected computer. Reopen Steam, wait until it is signed in, then launch the game again. In the Flock Around test, Steam Networking Sockets rejected a Spacewar certificate because the Linux Steam client retained the App ID of a previously played title (connection error 4003). Restarting Steam cleared that mismatch and allowed the client to connect.

Steam may show **Spacewar** while playing. Sprout uses App ID 480 for multiplayer and keeps the game's ID in `ogAppId` and your library. Sprout recognizes older files that use the game ID, omit the overlay preference, or were generated by previous Sprout releases (including the earlier genuine-ticket and `ForceOwnership` variants). Launch upgrades them to the current settings and preserves the overlay preference, EOS settings and original backups. Sprout leaves unrecognized configurations untouched and stops launch. Review the file before selecting **Original files**. That action saves edits beside the original file with a `.sprout-edited-` suffix. Treat these copies as private because they may contain credentials. Select UC-ONLINE2 again to create a fresh configuration.

This mode targets Steam multiplayer in Windows games. Sprout configures UC-ONLINE2 to answer DLC ownership checks for all DLC (`[DLC] UnlockAll=1`) and emulate peer-validated Steam auth tickets (`EmulateTicket=true`, `PassthroughTicket=false`) so sessions do not reject tickets issued for Spacewar; Steam ownership forcing stays off (`ForceOwnership=false`). Games that build a DLC list by enumerating Steam DLC still need explicit `[DLC]` entries; `UnlockAll` answers ownership queries for any DLC ID. Publisher servers that validate tickets or ownership server-side cannot be bypassed this way. The bundled `EOS_custom.dll` plugin supports optional Epic redirects and login options. For 64-bit Unity IL2CPP games that use Unity Gaming Services with Steam sign-in, Sprout also deploys `unity_auth_bypass.dll` to switch UGS sign-in to an anonymous session. For 64-bit Unity games that use Photon Realtime/PUN, Fusion or Voice, Sprout deploys `photon_universal.dll` and writes the matching `[Realtime]` or `[Fusion]` section to `union-crax.ini`. For Unity games that load the Steam API from `<Game>_Data/Plugins/x86_64`, Sprout deploys the bundled early overlay proxy as `version.dll`. Other upstream backend plugins are not installed. Games that require a separate multiplayer service may need additional support. Local saves may differ from your Steam Cloud saves. Changing modes does not migrate saves.

### Installed Steam DLC

In **Game settings → Compatibility**, enable **List installed and enabled Steam DLC at launch** for a game that builds its DLC menu from Steam. The switch starts off and resets when you restore **Original files**. Sprout refreshes the list before launch using the add-ons marked installed and enabled in your library. It excludes disabled entries, other stores and the base game. This setting does not install files or check the current account's licenses. The list is written under `[DLC]` alongside `UnlockAll=1`: it lets games that enumerate DLC see your installed add-ons, while `UnlockAll=1` still answers ownership checks for any DLC ID.

### Switching modes and saves

In Enshrouded, UC-ONLINE2 stored the test character in `uco_cloud` while the tested Online Fix package wrote to `FreeTP/UserSaves`. Sprout shows a notice when both folders exist beside the game executable. It leaves both profiles in place. Back up both folders with the game closed and return to the same mode to check your progress. Avoid copying files between profiles without confirming their formats match.

On Windows, Sprout remembers Steam’s registered process before launching Online Fix. After Stop, Sprout waits up to ten seconds for the game or a tracked child process to exit. It restores the previous process ID only if the registration still points to that exited process and the original Steam client is running. If Steam is running but its registered process ID points elsewhere for five seconds, Sprout asks you to exit Steam. Close any games first. If you exit Steam within the next 30 seconds, Sprout waits for two seconds of inactivity, reopens Steam once and resumes the launch when Steam registers. It never forces Steam to quit. If the wait expires, reopen Steam and press Play again. Switching away from UC-ONLINE2 or removing the installation cancels the pending launch.

### Steam overlay and Photon

**Steam overlay (Shift+Tab)** starts enabled each time you select UC-ONLINE2. Enable it in Steam as well. Close the game before changing the switch. Sprout remembers it for this installation while UC-ONLINE2 is active. Turn it off and retry if startup hangs. Steam can use a different shortcut if you customized it.

### EOS_custom plugin

Sprout checks common Unity and Unreal locations for the Epic Online Services SDK. The game details show detected components, and the UC-ONLINE2 settings show whether the plugin is installed and whether custom application settings are saved. Detection leaves sign-in settings unchanged.

On Windows, Sprout checks the launched process once after 15 seconds. If it can see the 64-bit EOS SDK, the launch log also reports whether it saw the plugin in that process. A launcher that starts a separate game process may give no result. A loaded plugin alone does not confirm a successful sign-in.

For Unreal games that append to `Saved/OnlineDebug.log`, Sprout checks recent entries from the current launch for `EOS_Connect_ExternalTokenValidationFailed`. The report identifies a rejected sign-in attempt, even if the game exits normally. It omits the raw line and cannot tell whether a later retry succeeded.

For 64-bit UC-ONLINE2 installations Sprout deploys the bundled `EOS_custom.dll` into `.sprout-uc-online2-plugins` beside the executable that runs the game (for Unreal games, the shipping executable in `Binaries/Win64`), repairs a missing copy before launch and replaces an older Sprout-installed copy. Selecting **Original files** removes the Sprout-installed copy; if you replaced the DLL yourself, Sprout leaves your file in place.

Open **Game settings → Compatibility → EOS_custom plugin settings** while UC-ONLINE2 is active. The optional values are saved per game and written to the `[EOS]` section of `union-crax.ini`; changing them while the mode is active updates the file immediately. Close the game before saving. The bundled plugin includes a built-in default Epic app, so EOS login works without any setup. Enter all five Epic IDs (`ProductId`, `SandboxId`, `DeploymentId`, `ClientId`, `ClientSecret`) to override that default app; partial IDs are kept in your library but omitted from `union-crax.ini` until all five are filled. `DisplayName` defaults to `Player`. `KeepGameApp` keeps the game's own Epic app for Device ID login without a redirect and works without credentials. `NoPresence` disables EOS presence; Sprout enables it by default for Far Far West and StarRupture because their EOS lobbies reject anonymous users with presence on. You can turn this setting off, and Sprout remembers your choice. `VerboseLog` enables plugin logging.

The client secret stays out of the library JSON and its rotating backup. Sprout migrates older library entries on save. It stores secrets in a separate owner-only file (`library.json.eos`), protected by Windows DPAPI on Windows. On other platforms the file relies on account permissions. Each library version refers to its own saved credentials. Removing a game keeps its secret available until the corresponding backup rotates out. To erase the secret from both versions, use **Remove secret on save** before removing the game. If a backup predates this change and its secret is missing, Sprout prompts you to re-enter it. The plugin needs a readable secret in the active `union-crax.ini` when all credentials are present. Keep that file private.

Leave the secret blank to keep the saved value, or select **Remove secret on save** to clear it. Sprout rejects overlong values before saving. If the plugin cannot be installed or repaired, check the plugin directory and permissions. If a file is locked during restore, close the application using it and retry **Original files**. Sprout keeps the recovery record until cleanup succeeds.

Upstream reports working support for Forever Skies (1641960), Palworld (1623730), StarRupture (1631270, with `NoPresence` enabled) and community-tested Subnautica 2 (1962700). Test multiplayer after game updates, and switch to **Original files** if the game rejects the redirected EOS session.

### Unity Gaming Services plugin

For 64-bit Unity IL2CPP games that reference Unity Gaming Services authentication, Sprout deploys the bundled `unity_auth_bypass.dll` into `.sprout-uc-online2-plugins` beside the executable. The plugin redirects `SignInWithSteamAsync` to anonymous UGS sign-in so the game receives a valid session even though UC-ONLINE2 uses Spacewar. It needs no configuration. The plugin preserves user-supplied replacements and is removed by **Original files** when Sprout installed it. Anonymous UGS accounts do not link Steam identity, so Steam-based friend lookups or cross-device progression may behave differently.

### Photon plugin

For 64-bit Unity games with detected Photon Realtime/PUN, Fusion or Voice components, Sprout deploys the bundled `photon_universal.dll` into `.sprout-uc-online2-plugins` beside the executable. The plugin redirects Photon application IDs on the wire and forces Custom authentication so games do not depend on the publisher's Steam ticket validation. Sprout writes the matching `[Realtime]` and/or `[Fusion]` section to `union-crax.ini`; a game with Voice detected also receives the Voice application ID.

Sprout's shared Photon applications are configured for Realtime/PUN, Voice and Fusion, and their Custom Authentication provider must point at `https://photon.lukewarmsodas.workers.dev` with rejection on authentication failure unchecked. Games work without any Photon setup. Open **Game settings → Compatibility → Photon plugin settings** to override the application IDs for one game, set a fixed nickname, enable `VerboseLog`, or select `KeepGameApp` to stay on the game's own Photon application with anonymous authentication when that application permits it. Everyone in a session must use the same application IDs. **Original files** removes the Sprout-installed plugin and Photon sections; a replacement DLL you supplied is left in place.

Photon free-tier applications have a concurrent-user limit and the shared authentication endpoint accepts every request. Do not reuse these Photon applications for anything else. Games that require the publisher's server-side identity checks may still fail after sign-in.

### Unity overlay proxy and Steam API selection

For 64-bit Unity games that keep `steam_api64.dll` under `<Game>_Data/Plugins/x86_64`, Sprout replaces that copy (leaving any duplicate beside the root executable untouched) and deploys the bundled early overlay proxy as `version.dll` beside the executable. Unity loads `version.dll` before graphics initialization, allowing Steam's overlay to hook the swapchain even though Unity only loads the Steam API later. Existing `version.dll` files are preserved, **Original files** removes Sprout's proxy, and Phasmophobia (739630) is skipped because it rejects extra files beside its executable.

### What Sprout detects

Before choosing a mode, check **Compatibility** for the engine, executable type and multiplayer components found for the selected game. Expand **Installation details** to see the Steam API paths relative to the game folder.

Sprout checks for Unity (including Mono and IL2CPP), Unreal Engine and Godot. It recognizes common Steamworks locations and Unity assembly names for Photon PUN, Realtime, Fusion, Voice, PlayFab, coherence, Unity Gaming Services, Mirror and Unity Netcode. For compiled Unity games it also reads the assembly list and IL2CPP metadata when present. Sprout leaves the game's Photon service and region settings alone; the optional Photon plugin only redirects application IDs and authentication on the wire.

Detection is local and read-only. A game may ship a component it never uses. A missing label can mean files were renamed, packed, or stored in an unusual location. Sprout keeps your selected mode. Test multiplayer with the same game build and region.

Use the [private multiplayer playtest](uc-playtest.md) to check overlay, invites, joining, voice and restoration separately.

## ReFix LAN and Mixed

1. Close the game, back up your saves and choose **Original files**. In **Game settings**, choose **Set up ReFix**. Sprout opens the [official releases](https://github.com/Coronitaa/ReFix/releases) when you select **ReFix releases**.
2. Follow the publisher's instructions for LAN or Mixed. Use matching game and ReFix versions for everyone in a private session. Sprout neither bundles nor runs the installer.
3. Choose **Check again**. Sprout reads ReFix.ini next to the selected executable, at the game root or in standard Unreal binary folders. The Steam game ID and Windows Steam library must match. For other layouts, select the correct game executable in settings.
4. Check the displayed mode. Both editions can use the same settings, so **ReFix** alone means the edition is uncertain. A warning about a conflict, an unsupported mode or missing files blocks launch until resolved. Detection does not guarantee multiplayer works. Use the [private playtest checklist](refix-playtest.md).
5. ReFix manages its profiles and backups. To change modes, update or verify the game, close it and use the official ReFix uninstaller. Choose **Check again** and confirm **Original files**. Sprout preserves your automatic update preference.

This integration targets the [v2.7.2](https://github.com/Coronitaa/ReFix/releases/tag/v2.7.2) layout. Legacy Online mode is unsupported. Live multiplayer and Proton compatibility require separate testing.

## Switching back and troubleshooting

- **To go back to Online Fix**, select **Online Fix** directly. To verify files, change the executable or choose a different launch mode, select **Original files** first.
- **Sprout cannot identify the DLL.** It prefers the matching Steam API DLL beside the executable. For UC-ONLINE2 it also recognizes a single matching DLL elsewhere in the game folder. Sprout stops if there are several possible matches and none is beside the executable.
- **Compatibility files changed.** A game update or repair may have replaced the DLL. Select **Original files**, check the executable, then reselect your mode. Sprout keeps a replacement DLL supplied by a game update. When restoring configuration files, Sprout saves any edits made while the mode was active in a sibling file with a `.sprout-edited-<hash>` suffix.
- **Backup unavailable.** Keep the backup and Sprout's state file together. Sprout stops if the backup is missing or fails its recorded checksum. Recover the original files from a known good backup before trying again.

See the [bundled build and checksums](../resources/uc-online2/README.md) for the exact files used.
