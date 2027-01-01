# UC-ONLINE2

Bundled from [v1.20.31](https://github.com/LukeWarmSodas/uc-online2/releases/tag/v1.20.31) at [`8e94a6b33ed3b3fc0980ee62de72ec78f250bf04`](https://github.com/LukeWarmSodas/uc-online2/tree/8e94a6b33ed3b3fc0980ee62de72ec78f250bf04). See [LICENSE.md](LICENSE.md).

Release archive SHA-256 is `91ec870e0e0754e34b730a46fdedfe32f22dec3078851ffd0e421bff36afe709`.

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
| `x86/steam_api.dll` | `34967eeefc633fc6d83c0c39c4ca0aafd9c5c1f72f3c820ef65b5c5ea2b5cf67` |
| `x64/steam_api64.dll` | `dc97302666a54214f5cbccbdcc404875944d65d94ad80eb1066a57dc61cba6c0` |
| `plugins/EOS_custom.dll` | `681d2945f852cebc852c2a4cc832c785805e36f827af81719980f4e6904ccf6e` |
| `plugins/unity_auth_bypass.dll` | `b8f9c58406a4d9f0fe02bd4494ebbafb1be2a8b66139701e446980d95c970edf` |
| `plugins/photon_universal.dll` | `666d20159a6b804c074a6822eb6df879cd55ab99c8cb97a567595bc0f6bd1dc5` |
| `plugins/overlay_proxy.dll` | `776d249ac9fa3a9d6003b655fa0dc44344b74ea8b3a43ddb682410570dd96e26` |
