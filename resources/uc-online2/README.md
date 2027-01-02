# UC-ONLINE2

Bundled from [v1.20.32](https://github.com/LukeWarmSodas/uc-online2/releases/tag/v1.20.32) at [`72c10a4a5328327a7c2ce1d61cbb5335af7bbcfe`](https://github.com/LukeWarmSodas/uc-online2/tree/72c10a4a5328327a7c2ce1d61cbb5335af7bbcfe). See [LICENSE.md](LICENSE.md).

Release archive SHA-256 is `7f8065b5f83defd5ad9ec125bc649c690fdbc5343653f43d8ba9d8172f750982`.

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
| `x86/steam_api.dll` | `2fda775ea775f90c73c7d2f0eaa342bafb8a8a254cb701062dd4524035f2ed18` |
| `x64/steam_api64.dll` | `d2169d121e399a0b6aead9bcee4aa929718b0d483e02512fda85cd1c15114cbd` |
| `plugins/EOS_custom.dll` | `2b4be04e9f86f82fe9d2b98706b5bbc4d74a56bbf5508c33a8b61d750307a9bb` |
| `plugins/unity_auth_bypass.dll` | `b505a9e09924f83f3557a794730613ffd580471b903d52cdfba87b28838dd8e3` |
| `plugins/photon_universal.dll` | `3d751dc2afdeae89fbf1350663d3c8b616d9ccca6d1165884b165ae55c8fc0db` |
| `plugins/overlay_proxy.dll` | `35446e74a7f6cac2546d4870e3622eecc957ee4825bc99966d2f5f23496b75ba` |
