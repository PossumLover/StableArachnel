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
For 64-bit games Sprout also bundles the optional `EOS_custom.dll` plugin, deploys it to
`.sprout-uc-online2-plugins` beside the game executable, and reads optional `[EOS]` settings
from `union-crax.ini` (configured in **Game Settings → Compatibility → EOS_custom plugin
settings**). No default Epic app credentials are baked into the binary: enter all five
Epic IDs in the plugin settings to redirect EOS, or enable `KeepGameApp`. Set the preferred
layer in **Game Settings → Compatibility mode**. Selecting **Original files** restores the
previous Steam API files and removes the Sprout-installed plugin copy; a replacement DLL
you supplied is left in place.

`EOS_custom.dll` was built with MinGW-w64 g++ from the v1.20.25 plugin sources
(`EOS_custom_plugin.cpp`, `eos_baked_creds.h`, `eos_auth_fallback.h`,
`eos_steam_accounts.h`), with MinHook 1.3.4 built from source and a fully static C/C++
runtime. Upstream's release pipeline normally supplies baked credentials; this build has
none, so user-supplied `[EOS]` credentials or `KeepGameApp=1` are required for redirects.

| File | SHA-256 |
| --- | --- |
| `x86/steam_api.dll` | `964faba08365d7f6678e7d2aab36dc734d0505e20acb8309a8c34f4b18fcfd61` |
| `x64/steam_api64.dll` | `b1bc05d93fe4e49e365b9f31b8b51fcdb82e6fb1b9c4e7377682ba3666444ade` |
| `plugins/EOS_custom.dll` | `1921e63fb91f7a3184bd393c6684e097e65cdf0507bfb80eed92aeda826e301d` |
