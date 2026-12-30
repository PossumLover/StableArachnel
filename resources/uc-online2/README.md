# UC-ONLINE2

Bundled from [v1.20.30](https://github.com/LukeWarmSodas/uc-online2/releases/tag/v1.20.30) at [`42a3136cbaff84a610d06f78e84a4c91974086ec`](https://github.com/LukeWarmSodas/uc-online2/tree/42a3136cbaff84a610d06f78e84a4c91974086ec). See [LICENSE.md](LICENSE.md).

Release archive SHA-256 is `569f481093e4249300c234dc12358ff6446bb0a593baaea6bd710c4ca0923afa`.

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
| `x86/steam_api.dll` | `e0b5fad863778516139e095431e2472a8ef9c81df4309cf2400a91a5822df46b` |
| `x64/steam_api64.dll` | `10d639fe3b9076d33211e5cc12b593ecc0499f6cb07ee4e396a4947727532712` |
| `plugins/EOS_custom.dll` | `86cc37960ffd4f7dc890c668622ca3eb8fceae6059242a61670b270aa3a57020` |
| `plugins/unity_auth_bypass.dll` | `d36ad7355d98e547277bd6daf08ec4d5316466900476186623c63ccaf99db7c1` |
| `plugins/photon_universal.dll` | `b9c4901e1e03e14615afe6149a01d19b3a386211ce215c75b444d4e27ed5377d` |
| `plugins/overlay_proxy.dll` | `4047da7624ed4c414f045699c232c81668f0fef4860d99295696ee678a394527` |
