# Mods in Sprout

Open an installed game's details and choose **Mods** (the puzzle piece). Games with the Workshop badge also have a shortcut to **Browse**. Close the game before making changes. Only install files you trust. Mods may include executable code.

## Try a Workshop item in Teardown

1. Open **Mods → Browse → Steam Workshop**. Paste [this Teardown item](https://steamcommunity.com/sharedfiles/filedetails/?id=2713320687) or enter `2713320687` and select **Search**. Sprout checks the item's game ID. Text search needs a Steam Web API key in **Options**.
2. Select **Download for review** when available. Some public items only expose metadata. For these items Sprout downloads and verifies Valve's SteamCMD installer on first use on Windows and x86 Linux. Initial updates can take several minutes. Sprout reuses its local copy and signs in anonymously. Linux requires tar and 32-bit runtime libraries. You can override the executable under **Options**. If anonymous access fails, use **Open page**, subscribe in Steam and wait for Steam to finish downloading.
3. Clear the query and use **List local** to find installed and cached items. If the library isn't detected, set its path in **Options**. Choose **Review installation**. Check the destination, file list and replacement count before choosing **Install**.
4. On Windows, Sprout uses the [Teardown local mods folder](https://www.teardowngame.com/modding/) under Documents/Teardown/mods. Launch the game and look under local mods. Keep only one copy active in the game if you're also subscribed.
5. Quit the game, disable the mod in **Installed**, and check that the local copy is gone. Enable it again or remove it. Steam manages the original subscription independently. **Check for updates** lets you review a new version before replacing a managed copy.

## Other sources and targets

- Browse Thunderstore by community slug. Nexus Mods and CurseForge require provider API keys and may restrict downloads. Use **Options** to override game identifiers. Keys are used in memory. Sprout does not save them to settings.
- **Import** accepts a folder, ZIP, 7z or DLL. Install 7-Zip for 7z support. Archive limits include 20,000 entries, 256 MiB per file and 2 GiB expanded in total. Workshop payloads have a 1 GiB limit.
- Start with **Automatic**. Sprout recognizes layouts for Teardown, RimWorld, Don't Starve Together, Project Zomboid, Unreal Paks and BepInEx. Check the mod author's requirements. Game-specific packaging and load order can still require manual setup.
- Install required dependencies first. For a BepInEx plugin, import the matching [official loader package](https://github.com/BepInEx/BepInEx/releases) locally with the BepInEx loader target. Sprout tracks it as `bepinex`. It does not choose a runtime or architecture for you.

## Profiles, backups and removal

**Modpacks** saves named selections of enabled mods. A profile refers to mods already installed. Export enabled mods as a ZIP to move the files. Configuration files are optional and may contain personal information. Review them before sharing and respect redistribution permissions.

Sprout tracks managed files with SHA-256, saves originals before replacement and attempts rollback if installation fails. A modified or missing file can block a change. Preserve your edits separately before restoring the expected version. If rollback reports an error, keep the backups and stop changing that installation until the files are reconciled.

Keep the `SproutModLibrary` folder in the user's local data directory. It holds installation records, cached content and backups outside the launcher reset directory. Remove managed mods before moving or deleting game folders. Neither library recovery nor mod profiles back up game saves.
