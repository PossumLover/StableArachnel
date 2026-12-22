# UC-ONLINE2 manual playtest

Test only Steam games you own. Sprout enables DLC ownership answers (`[DLC] UnlockAll=1`) and emulated peer-validated Steam tickets (`EmulateTicket=true`, `PassthroughTicket=false`) for UC-ONLINE2, with `ForceOwnership=false`. With the installed DLC list on, compare the in-game menu with the enabled add-ons in Sprout. Disable one add-on and relaunch to check that the list refreshes. A successful launch alone verifies neither ownership nor multiplayer.

## Prepare

- [ ] Start Steam with the account that owns the game. Confirm all consenting friends have the same game version and agree to a private session.
- [ ] Close the game and wait for downloads and verification to finish. In Sprout, select **Game settings → Compatibility mode → Original files**.
- [ ] Check **Launch → Executable** points to the game. Record the Steam API DLL checksum and the presence and checksums of `steam_appid.txt` and `union-crax.ini` for comparison after restore.

## Play

- [ ] Enable the Steam overlay in Steam. Select **UC-ONLINE2** in Sprout. Confirm **Steam overlay (Shift+Tab)** starts on and note any Photon components shown. For a 64-bit Unity Photon game, confirm **Photon plugin settings** reports the plugin installed and the shared or custom Photon application settings ready.
- [ ] On Windows, if Sprout cannot locate the active Steam client, close your games, choose **Steam → Exit**, then reopen Steam and sign back in. Retry before changing the installation.
- [ ] Launch the game from Sprout. Record the game build, platform, Steam App ID and whether the main menu opens. Check the log for Spacewar (480) and the correct original game ID. Confirm Steam presence, then test hosting and joining separately. Check the launch log for a Steamworks initialization error even if the menu opens.
- [ ] Press **Shift+Tab** to open the Steam overlay. Press it again to return to the game.
- [ ] Have a friend host a private session and send you a Steam invite. Confirm you receive it and accept it.
- [ ] For a Photon game, verify you actually join the same private room. Confirm both players see each other and can see each other's actions in gameplay. In `%TEMP%\uc_online2.log`, confirm the Photon plugin module activated and no `CustomAuthenticationFailed` or `InvalidAuthentication` response appears.
- [ ] If the game uses Photon Voice, test voice separately in both directions and confirm the Voice application ID was used for the second peer.
- [ ] Close the game. Turn the overlay off, reopen settings, and confirm the switch stays off. Relaunch and record whether the overlay opens. Repeat with it turned on.
- [ ] If comparing Steam accounts, record the exact outcome for each. A failed launch can also indicate a missing runtime or incompatible build.

## Optional second pass

Record three results separately — whether **Shift+Tab** opens the overlay, whether the invite arrives and whether accepting it connects the guest.

- [ ] Leave your friend’s private session and close the game. Restart both Sprout and Steam, relaunch the game and reconnect to the same session.
- [ ] Switch hosts. Invite your friend to your private session and confirm they can join.
- [ ] Back up your saves before switching modes. Return to the same mode you used to save and confirm your latest progress loads.
- [ ] If you both own a multiplayer game built on a different engine, repeat the private session test and compare results.

## Verify restore

- [ ] Close the game, wait for downloads and verification to finish, then select **Original files**.
- [ ] Compare the DLL checksum and configuration file presence and checksums with your baseline. If the game updated during testing, see [Switching back and troubleshooting](compatibility.md#switching-back-and-troubleshooting).
- [ ] Relaunch the game and confirm it starts with **Original files** selected.
