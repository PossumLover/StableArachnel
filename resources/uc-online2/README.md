# UC-ONLINE2

Bundled from [v1.20.27](https://github.com/LukeWarmSodas/uc-online2/releases/tag/v1.20.27) at [`b51f3335aca60532bcce0ec3aad78af2ac73a3c7`](https://github.com/LukeWarmSodas/uc-online2/tree/b51f3335aca60532bcce0ec3aad78af2ac73a3c7). See [LICENSE.md](LICENSE.md).

Release archive SHA-256 is `28e58c46e089cabbe5b2d91546125401a6d8df039f38d08bd5f637d76f947217`.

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
| `x86/steam_api.dll` | `9bc9b13d1a7cbb7458ce379df53c618e96e5bc5f60f48ac3ad1e6f16bfef3500` |
| `x64/steam_api64.dll` | `97730f25454862525ced2b48b74ca3221605591f2b41be545c30707da4d4698a` |
| `plugins/EOS_custom.dll` | `d1e431204f6e53e32b94749e4e6c626273fede2bad671bcf18372060c6449969` |
| `plugins/unity_auth_bypass.dll` | `56cae58ded6be69064a92a4096c460fa24026a4e88cfbbea1dcd188da530e85f` |
| `plugins/photon_universal.dll` | `d56489dbc1a5ef9f8d4ce5434507286766ad52dd29862bf943d4ad7728a8f283` |
| `plugins/overlay_proxy.dll` | `df3c1aef47af94c49b420d733d98d93ce0e1bd516914f4078f2a51dff3288d47` |
