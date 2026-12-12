# Choosing a compatibility mode

Open an installed game in Sprout and go to **Game settings → Compatibility mode**. Close the game and wait for downloads and verification to finish before switching.

| Mode | What Sprout does |
| --- | --- |
| Original files | Restores the previous Steam API files and switches off Online Fix. |
| Online Fix | Enables the existing Online Fix package. This option appears only when Sprout detects one. |
| Offline Mode | Uses the offline DLL or a custom offline DLL you select. |
| ReFix | Detects a separately installed ReFix LAN or Mixed setup and launches the selected Windows Steam game. |
| UC-ONLINE2 | Uses the bundled Steam API DLL matching the Windows game, with Spacewar (480) for multiplayer and local saves. |

## Using UC-ONLINE2

1. Check **Launch → Executable**. Select the program that runs the game. Some games start a separate launcher first. For Unreal games, look for the game executable in the game's `Binaries/Win64` folder.
2. Select **UC-ONLINE2**. Sprout disables the existing Online Fix overlay and backs up the Steam API DLL, the Steam app ID file and any existing `union-crax.ini`.
3. Start Steam, sign in with the account that owns the game and launch the game from Sprout.

Steam may show **Spacewar** while playing. Sprout uses App ID 480 for multiplayer and keeps the game's ID in `ogAppId` and your library. Existing Sprout-generated configurations update automatically at launch. The overlay preference and original backups are preserved. Custom configurations require review.

This mode targets Steam multiplayer in Windows games. It requests genuine Steam tickets. The optional backend plugins and overlay proxies from the upstream patcher are not installed. Games that require a separate multiplayer service may need additional support. Local saves may differ from your Steam Cloud saves. Changing modes does not migrate saves.

### Steam overlay and Photon

**Steam overlay (Shift+Tab)** starts enabled each time you select UC-ONLINE2. Enable it in Steam as well. Close the game before changing the switch. Sprout remembers it for this installation while UC-ONLINE2 is active. Turn it off and retry if startup hangs. Steam can use a different shortcut if you customized it.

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
