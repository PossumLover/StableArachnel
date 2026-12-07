# Driving Sprout from a shell

A local session (a person, or a model running commands) can ask the **running** Sprout to
act through its real UI code paths. A second `SproutLauncher` process hands the request over
the single-instance socket (current user only) and exits.

| Command | Does |
|---|---|
| `SproutLauncher --launch <gameId>` | Launches the game as the Play button does. Fire and forget. |
| `SproutLauncher --install <gameId or title> [--source <sourceId>]` | Installs the game as the details page's Install button does, and prints one JSON line. |

Neither one is an `arachnel://` URL verb, and none should be added: web pages can open
those links, and a page must not be able to start games or downloads.

## `--install`

stdout carries exactly one JSON object, and the exit code repeats its `status`. The
`=== Arachnel started` banner goes to stderr.

| status | exit | meaning / what to do next |
|---|---|---|
| `started` | 0 | Download started; `jobId`, `entryId`, `title`, `sourceId`. |
| `matches` | 3 | No exact title or id. `matches[]` holds `{id, title}`; run again with an id. |
| `sources` | 3 | Several install sources, or `--source` named none of them. Run again with a `sourceId` from `sources[]`. |
| `not_found` | 4 | Nothing in the catalog matches. |
| `installed` | 5 | Already installed. |
| `downloading` | 6 | Already downloading; `jobId`. |
| `needs_choice` | 7 | The UI would show a dialog (`reason`: `library` = several game libraries, `addons` = DLC to pick, `proton` = Proton-GE missing). Sprout opened the game's page; the user finishes there. |
| `busy` | 8 | The catalog or the game's DLC list is still loading. Retry in a few seconds. |
| `usage` | 2 | No game given. |
| `not_running` / `error` | 1 | Sprout isn't running (start it first: unlike `--launch`, `--install` never starts it), or the running copy is too old to answer. |

A title only picks a game when it is the only one that matches exactly (ignoring case,
spaces and punctuation). Partial matches are always returned as `matches`, even a single
one, so a typo never starts a 50 GB download.

On Windows the launcher is a GUI program, so PowerShell does not wait for it unless its
output is piped: use `SproutLauncher --install X | Out-String` (then `$LASTEXITCODE`), or
call it from Git Bash, which always waits.

Code: `src/core/install/cli_install.*` (decisions, tested in `tests/cli_install_tests.cpp`),
`CoreController::answerCliInstall` (wiring to the real install path), `src/app/main.cpp`.
