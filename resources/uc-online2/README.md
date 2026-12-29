# UC-ONLINE2

Bundled from [v1.20.28](https://github.com/LukeWarmSodas/uc-online2/releases/tag/v1.20.28) at [`3152c9edbb8d0289d7f83917eadf01ae719e1004`](https://github.com/LukeWarmSodas/uc-online2/tree/3152c9edbb8d0289d7f83917eadf01ae719e1004). See [LICENSE.md](LICENSE.md).

Release archive SHA-256 is `226b2ff3f6181d20850e0f77b72ce6966adb04ea257f916e0fde9cf888b08a1b`.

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
with no setup. Entering all five Epic IDs overrides the built-in app, and `KeepGameApp` keeps
the game's own app for Device ID login. Sprout enables `NoPresence=1` by default for Far Far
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
For 64-bit Unity games that use Photon Realtime/PUN, Fusion or Voice, Sprout deploys
`photon_universal.dll` from the same archive and writes the matching `[Realtime]` or
`[Fusion]` section to `union-crax.ini`. Point each Photon application's Custom Authentication
provider at `https://photon.lukewarmsodas.workers.dev` and uncheck rejection on failure.

| File | SHA-256 |
| --- | --- |
| `x86/steam_api.dll` | `30aece5b8f1d65e9bd7b0975872ebcfd8486d5f153735704b5c16b07478d9010` |
| `x64/steam_api64.dll` | `6bf02dd17002ad36e57b87b048e91de0e60123d2f9c2805b80a8dafeef19a81f` |
| `plugins/EOS_custom.dll` | `8a9fd92f9e3c10d3222a5b2ed6145ed11fd78cdad992dab07c7af213e3d353d0` |
| `plugins/unity_auth_bypass.dll` | `afd0f28719d12b23ab12374f40867bbcb1be13279b40a3dbaf97adacb1f6c066` |
| `plugins/photon_universal.dll` | `33360fa97e2874f8b23b991eb80e8d164b617d8ff9d8dbf1ab2bf716e391933a` |
| `plugins/overlay_proxy.dll` | `10fc0eb3db28142b2645a24d60b47a4ccb7972f5610c78d54a176f691c26a0b5` |
