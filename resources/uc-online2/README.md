# UC-ONLINE2

Bundled from [v1.20.26](https://github.com/LukeWarmSodas/uc-online2/releases/tag/v1.20.26) at [`b5baf0d86e3f9cb5ad13c6bde57071ee3e033893`](https://github.com/LukeWarmSodas/uc-online2/tree/b5baf0d86e3f9cb5ad13c6bde57071ee3e033893). See [LICENSE.md](LICENSE.md).

Release archive SHA-256 is `033934ce750125d37fb6c0bdadb4a7420ea90b1a51a0183c87fcb0f46f094fc4`.

The bundled x86 and x64 Steam API DLLs include the [lobby callback correction](https://github.com/PossumLover/uc-online2/commit/9287750a1a4d98abc4b738c70550f5266bb981bd) and identify themselves as **1.20.26.1**. They were built from [`b2afbf7e74c9618a48704be5c0f5da640d0cf73e`](https://github.com/PossumLover/uc-online2/tree/b2afbf7e74c9618a48704be5c0f5da640d0cf73e) in [GitHub Actions](https://github.com/PossumLover/uc-online2/actions/runs/52610514100). The build's release ZIP SHA-256 is `f5bcfdd8b6ca1d5d058b492908450ff68fb34cef83d435bad920a30509d224a8`. The plugin DLLs come from the upstream v1.20.26 release archive.

The correction preserves the registered lobby-enter callback when a call result changes the callback map, dispatches successful call results once, and selects the most recent lobby-enter handler. Flock Around 1.2.27 was tested with the equivalent correction on Windows and Linux (Proton).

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
| `x86/steam_api.dll` | `2412d7ff8be2a6a79ba1573bd91df578fddb551c1b10a9476f100c3316aa3f0d` |
| `x64/steam_api64.dll` | `60ad63b056af6fb6640df8e329c75fe3133e685ce8c3f711b374d810bff6b2ab` |
| `plugins/EOS_custom.dll` | `5da893cbc19b1b323a45d4f1e7f8e62603e3e3519e78f48a8b19b165670ef787` |
| `plugins/unity_auth_bypass.dll` | `3ab03d859440f2252065c3d5a2d73cf74c4fb8ba3a76fb7afe6ea469b4e603ab` |
| `plugins/photon_universal.dll` | `c266efd1049ee8d7ce8f671d71240aa84994081e31c9f1f30f26c7ab167898bf` |
| `plugins/overlay_proxy.dll` | `fef038336b6de7b6a8c4f3fbe385a839aebc75db1d08dc2343909c51bcd51b3e` |
