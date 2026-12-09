# Driving Sprout from a shell

A local session (a person, or a model running commands) can ask the **running** Sprout to
act through its real UI code paths. A second `SproutLauncher` process hands the request over
the single-instance socket (current user only), prints Sprout's one-line JSON answer, and
exits. Over SSH, the same commands drive Sprout on another machine.

| Command | Does |
|---|---|
| `SproutLauncher --launch <gameId or title> [--option <optionId>]` | Launches a library game as the Play button does. |
| `SproutLauncher --install <gameId or title> [--source <sourceId>] [--dlc all\|none\|<id,id>]` | Installs a catalog game as the details page's Install button does. |

Neither one is an `arachnel://` URL verb, and none should be added: web pages can open
those links, and a page must not be able to start games or downloads.

Both answer the same way: stdout carries exactly one JSON object with `status` and
`message`, and the exit code repeats the `status`. The `=== Arachnel started` banner goes
to stderr. Where the UI would ask the user something, the answer lists the choices and the
caller runs the command again with one picked; no dialog opens on a screen nobody may be
watching. Only the choices that need the UI itself (which library, installing Proton) still
open the game's page.

A title only picks a game when it is the only one that matches exactly (ignoring case,
spaces and punctuation). Partial matches are always returned as `matches`, even a single
one, so a typo never starts a 50 GB download or the wrong game.

## `--install`

Catalog ids for Steam games are `steam-<appid>`.

| status | exit | meaning / what to do next |
|---|---|---|
| `started` | 0 | Download started; `jobId`, `entryId`, `title`, `sourceId`, and `dlc[]`, the DLC ids it installs. |
| `matches` | 3 | No exact title or id. `matches[]` holds `{id, title}`; run again with an id. |
| `sources` | 3 | Several install sources, or `--source` named none of them. Run again with a `sourceId` from `sources[]`. |
| `addons` | 3 | The game has DLC and no `--dlc` was given, or `--dlc` named ids it doesn't have. `addons[]` holds `{id, title}`; run again with `--dlc all`, `--dlc none`, or `--dlc <id,id>`. |
| `not_found` | 4 | Nothing in the catalog matches. |
| `installed` | 5 | Already installed (with the DLC `--dlc` asked for). `addons[]` lists its DLC as `{id, title, installed}`; `addonsLoading: true` instead means the DLC list is still being fetched, so run again to see it. |
| `downloading` | 6 | Already downloading; `jobId`. |
| `needs_choice` | 7 | Only the UI can settle it (`reason`: `library` = several game libraries, `proton` = Proton-GE missing). Sprout opened the game's page; the user finishes there. |
| `busy` | 8 | The catalog or the game's DLC list is still loading. Retry in a few seconds. |
| `usage` | 2 | No game given. |
| `not_running` / `error` | 1 | Sprout isn't running (start it first: `--install` never starts it), or the running copy is too old to answer. |

`--dlc` is checked against the game's own DLC list, so `--dlc all` on a game without DLC
simply installs the game. A game with DLC is never installed without an answer to `--dlc`.

On an installed game, `--dlc` adds the DLC it does not have yet and answers `started` with
`dlc[]` listing only what is added. A source that owns its downloads (steamidra) gets them
through an update of the game carrying its installed DLC plus the new ones, so a newer build
of the game comes along if there is one; other sources download each DLC on its own.

## `--launch`

| status | exit | meaning / what to do next |
|---|---|---|
| `started` | 0 | The launch was handed to Play's code path; `gameId`, `title`, `optionId` when one was picked. Whether the game then ran is in its launch log (`launch-<gameId>.log` in Sprout's data folder). |
| `starting` | 0 | Sprout was not running. This process starts it, launches the game once the library has loaded, and stays running as Sprout. |
| `matches` | 3 | No exact title or id among library games; `matches[]` holds `{id, title}`. |
| `options` | 3 | Several launch options and none saved (Play would show its picker), or `--option` named none of them. `options[]` holds `{id, title, executable, arguments, default}`; run again with `--option <id>`. |
| `not_found` | 4 | No library game matches. |
| `not_installed` | 5 | In the library but not installed. |
| `running` | 6 | This game is already running. |
| `busy` | 8 | Another game is running (`runningGameId`), a launch is still starting, or the game is downloading (`jobId`). |
| `usage` | 2 | No game given. |
| `not_running` / `error` | 1 | Sprout closed while answering, or the running copy is too old to answer (copies before v0.3.18 take `--launch` one way and print nothing). |

`--option` launches with that option once; it does not save it as the game's choice.

## Notes

On Windows the launcher is a GUI program, so PowerShell does not wait for it unless its
output is piped: use `SproutLauncher --install X | Out-String` (then `$LASTEXITCODE`), or
call it from Git Bash, which always waits.

Over SSH on Linux, give the command the desktop session's environment
(`WAYLAND_DISPLAY`, `DISPLAY`, `XDG_RUNTIME_DIR`, `DBUS_SESSION_BUS_ADDRESS`) so it finds the
running Sprout.

Code: `src/core/install/cli_install.*` and `src/core/launch/cli_launch.*` (decisions,
tested in `tests/cli_install_tests.cpp` and `tests/cli_launch_tests.cpp`),
`InstallFacade::answerCliInstall` and `LibraryFacade::answerCliLaunch` (wiring to the real install and
launch paths), `src/app/main.cpp`.
