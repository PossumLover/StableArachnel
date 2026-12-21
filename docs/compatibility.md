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

**Automatic** is the default for eligible, unplayed Windows Steam games with original files or an active Online Fix package. Existing manual choices, past sessions, Offline Mode and managed UC installations keep their settings. Choose **Automatic** to opt in on an existing game. Choose a specific mode to pin it, even when it already matches the automatic choice.

Sprout prioritizes your successful results and skips failed ones. It then checks the Windows 64-bit reports below. Sprout combines the catalog with cached Steam categories for the same app ID. Single-player-only games without conflicting multiplayer indicators prefer Offline Mode even when OnlineFix is bundled. This requires a matching Steam API library beside the executable or a single matching library elsewhere. Steamworks alone can provide achievements. Co-op, multiplayer, Photon and other detected network services rule out automatic single-player detection. Missing metadata alone does not establish single-player support.

For other games, Sprout prefers an installed Online Fix package, then UC-ONLINE2 with a single matching Steam API library, then Original files. If every usable choice has failed, choose manually or reset a result. A one-off alternate executable skips automatic setup. Sprout leaves ReFix installations alone. Selecting Automatic applies the current choice immediately. Changing a test result updates the choice for the next launch.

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

Steam may show **Spacewar** while playing. Sprout uses App ID 480 for multiplayer and keeps the game's ID in `ogAppId` and your library. Existing Sprout-generated configurations update automatically at launch. The overlay preference and original backups are preserved. Custom configurations require review.

This mode targets Steam multiplayer in Windows games. Sprout configures UC-ONLINE2 to answer DLC ownership checks for all DLC (`[DLC] UnlockAll=1`), answer Steam ownership checks for the game's real App ID (`ForceOwnership=true`), and emulate peer-validated Steam auth tickets (`EmulateTicket=true`, `PassthroughTicket=false`) so sessions do not reject tickets issued for Spacewar. Games that build a DLC list by enumerating Steam DLC still need explicit `[DLC]` entries; `UnlockAll` answers ownership queries for any DLC ID. Publisher servers that validate tickets or ownership server-side cannot be bypassed this way. The bundled `EOS_custom.dll` plugin supports optional Epic redirects and login options; the other upstream backend plugins and overlay proxies from the upstream patcher are not installed. Games that require a separate multiplayer service may need additional support. Local saves may differ from your Steam Cloud saves. Changing modes does not migrate saves.

### Switching modes and saves

In Enshrouded, UC-ONLINE2 stored the test character in `uco_cloud` while the tested Online Fix package wrote to `FreeTP/UserSaves`. Sprout shows a notice when both folders exist beside the game executable. It leaves both profiles in place. Back up both folders with the game closed and return to the same mode to check your progress. Avoid copying files between profiles without confirming their formats match.

On Windows, Sprout remembers Steam’s registered process before launching Online Fix. After Stop, Sprout waits up to ten seconds for the game or a tracked child process to exit. It restores the previous process ID only if the registration still points to that exited process and the original Steam client is running. If Steam is running but its registered process ID points elsewhere for five seconds, Sprout asks you to exit Steam. Close any games first. If you exit Steam within the next 30 seconds, Sprout waits for two seconds of inactivity, reopens Steam once and resumes the launch when Steam registers. It never forces Steam to quit. If the wait expires, reopen Steam and press Play again. Switching away from UC-ONLINE2 or removing the installation cancels the pending launch.

### Steam overlay and Photon

**Steam overlay (Shift+Tab)** starts enabled each time you select UC-ONLINE2. Enable it in Steam as well. Close the game before changing the switch. Sprout remembers it for this installation while UC-ONLINE2 is active. Turn it off and retry if startup hangs. Steam can use a different shortcut if you customized it.

### EOS_custom plugin

For 64-bit UC-ONLINE2 installations Sprout deploys the bundled `EOS_custom.dll` into `.sprout-uc-online2-plugins` beside the game executable and repairs a missing copy before launch. Selecting **Original files** removes the Sprout-installed copy; if you replaced the DLL yourself, Sprout leaves your file in place.

Open **Game settings → Compatibility → EOS_custom plugin settings** while UC-ONLINE2 is active. The optional values are saved per game and written to the `[EOS]` section of `union-crax.ini`; changing them while the mode is active updates the file immediately. Close the game before saving. Enter all five Epic IDs (`ProductId`, `SandboxId`, `DeploymentId`, `ClientId`, `ClientSecret`) to redirect EOS; partial IDs are kept in your library but omitted from `union-crax.ini` until all five are filled. `DisplayName` defaults to `Player`. `KeepGameApp` keeps the game's own Epic app for Device ID login without a redirect and works without credentials. `NoPresence` disables EOS presence (needed by StarRupture); `VerboseLog` enables plugin logging. No default Epic app credentials are included in the bundled plugin, so redirects require your own IDs.

Upstream reports working support for Forever Skies (1641960), Palworld (1623730), StarRupture (1631270, with `NoPresence` enabled) and community-tested Subnautica 2 (1962700). Test multiplayer after game updates, and switch to **Original files** if the game rejects the redirected EOS session.

### What Sprout detects

Before choosing a mode, check **Compatibility** for the engine, executable type and multiplayer components found for the selected game. Expand **Installation details** to see the Steam API paths relative to the game folder.

Sprout checks for Unity (including Mono and IL2CPP), Unreal Engine and Godot. It recognizes common Steamworks locations and Unity assembly names for Photon PUN, Realtime, Fusion, Voice, PlayFab, coherence, Mirror and Unity Netcode. For compiled Unity games it also reads the assembly list when present. Sprout leaves the game's Photon service and region settings alone.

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
