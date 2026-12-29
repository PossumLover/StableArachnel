# UC-ONLINE2

Bundled from [v1.20.29](https://github.com/LukeWarmSodas/uc-online2/releases/tag/v1.20.29) at [`a4e6fadb7604732eab576146f0a21ec069c1a73e`](https://github.com/LukeWarmSodas/uc-online2/tree/a4e6fadb7604732eab576146f0a21ec069c1a73e). See [LICENSE.md](LICENSE.md).

Release archive SHA-256 is `093587ee1de6c69f3ec6cdca750b46e1f70d8026ea07b881ebc9433ccfc8d9c3`.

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
| `x86/steam_api.dll` | `a55a10ff1c45ef37a8084e0fce41a76b7f38be32895933d96cee3961a7774754` |
| `x64/steam_api64.dll` | `6342e5ca0d030af3d528216462b8bb2c1869c0794fb145a830a8d5419d079925` |
| `plugins/EOS_custom.dll` | `00ecaee80369b7a8eb1785842343d14f7b40707f24a3056fc0973a1bf5457e6b` |
| `plugins/unity_auth_bypass.dll` | `9f5caf0244cba2fa62b0dffc8e3524f78e6c64fdd5c975ca79a09848030fcda7` |
| `plugins/photon_universal.dll` | `358cae7721a8aeb1230a0f439d89aaa3cdf135decb4b2e455f9c3a74e951dac4` |
| `plugins/overlay_proxy.dll` | `d3d9e4a651dc585155390db17661d688bf3162b928115e41bc72acd49d298569` |
