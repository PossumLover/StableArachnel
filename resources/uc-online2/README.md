# UC-ONLINE2

Bundled from [v1.20.25](https://github.com/LukeWarmSodas/uc-online2/releases/tag/v1.20.25) at [`d7c381f15c3f8d11319817e15882a7fec2445184`](https://github.com/LukeWarmSodas/uc-online2/tree/d7c381f15c3f8d11319817e15882a7fec2445184). See [LICENSE.md](LICENSE.md).

Release archive SHA-256 is `a2540cb5d63f0b82c6f16da7f3226336093bc4ef3d689f68f2c3cbff02bf2ff3`.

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

`EOS_custom.dll` comes from the upstream v1.20.25 release archive with the project's default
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
| `x86/steam_api.dll` | `964faba08365d7f6678e7d2aab36dc734d0505e20acb8309a8c34f4b18fcfd61` |
| `x64/steam_api64.dll` | `b1bc05d93fe4e49e365b9f31b8b51fcdb82e6fb1b9c4e7377682ba3666444ade` |
| `plugins/EOS_custom.dll` | `14c7ce8dd2d32cd6fb969adb27d377516f63ed59483b87a9cc04313bda4d7815` |
| `plugins/unity_auth_bypass.dll` | `f9a7f27efe94304509d1671e4cd8cf15b5b7f11a8f14ad02caf9b03805ae5219` |
| `plugins/photon_universal.dll` | `e61934bdaebf8aff806d7ad612709a070fe12cfe2a57fb13a24e99150cd3d719` |
| `plugins/overlay_proxy.dll` | `0b366de2ce591cf4ad6e046f6bf8959693a2758fb5aaac61feb79add76f3a41e` |
