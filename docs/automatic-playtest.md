# Automatic compatibility playtest

Use an installed game with two available modes. Back up saves and close the game before switching modes.

## Mode selection and controls

- [ ] In **Game settings → Compatibility**, select **Automatic**. Check which mode Sprout recommends and why. Launch and verify the active mode matches the recommendation.
- [ ] Choose a different mode manually. Reopen settings and relaunch. Confirm the override persists until you select **Automatic** again.
- [ ] Select **Offline Mode** and confirm the custom DLL picker appears. Switch away and confirm it disappears.
- [ ] With **Original files** active, expand **Set up ReFix** and check that **Check again** is available. On a separate ReFix installation, confirm Sprout shows its status and blocks conflicting mode changes.

- [ ] Try a single-player-only game with a matching Steam API library. Check that Automatic selects Offline Mode. Check a mixed single-player and co-op game and confirm it stays eligible for multiplayer.
- [ ] Check a game without play-mode metadata and confirm Sprout does not label it single-player.
- [ ] With both multiplayer modes available and no saved results, check that Automatic prefers UC-ONLINE2. Mark it Failed and confirm Online Fix is next. Reset the result after testing.
- [ ] For a previously played game with no explicit mode choice, check that Sprout explains why it keeps the active mode when the recommendation differs.

## Saves and results

- [ ] In a game with separate save profiles, create a distinct test save in each mode. Switch back to each mode and confirm its own save loads without copying files.
- [ ] After a launch error, record the active mode and exact error. Confirm **My multiplayer test** stays unchanged.
- [ ] For the active mode, leave multiplayer **Untested** if you only see a server list. Mark **Worked** after a successful private join or host and **Failed** only after a connection attempt fails.
