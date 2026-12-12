# UC-ONLINE2

Sprout's optional UC-ONLINE2 mode uses the unmodified x86 and x64 Steam API DLLs
from the [upstream development build](https://github.com/UnionCrax-Team/uc-online2/actions/runs/43827230836)
of commit [524943dd7bd0b06a9e853dd5bd28192fdbfada36](https://github.com/PossumLover/uc-online2/tree/524943dd7bd0b06a9e853dd5bd28192fdbfada36).
The associated source is available in that fork. See [LICENSE.md](LICENSE.md).

Sprout requests Spacewar (480) for multiplayer and keeps the original game ID in `ogAppId`.
It leaves Steam ownership and ticket checks enabled
and does not install the optional plugins. Set the preferred layer in **Game Settings →
Compatibility mode**. Selecting **Original files** restores the previous Steam API files.

| File | SHA-256 |
| --- | --- |
| `x86/steam_api.dll` | `09f25e3113026ac834d182c77aa65c6c77be208b183b5d833e85548205717563` |
| `x64/steam_api64.dll` | `bd2034360b7bf43d3f73b08567fcb00c376b018ada51885d00ae76cbeddd41f9` |
