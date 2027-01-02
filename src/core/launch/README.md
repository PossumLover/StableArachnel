# Launch domain

This domain turns an installed `LibraryGame` into a tracked application process.
It consumes launch hints supplied by the source plugin and applies local user
overrides where supported.

## Main types

- `LaunchController` coordinates the QML-facing launch flow.
- `LaunchResolver` turns game state and plugin `LaunchInfo` into a resolved path.
- `ProcessLauncher` starts the resolved executable.
- `ProcessTracker` observes the running child process.

`LaunchController` asks `PluginHost` for `ISourcePlugin::launchInfo`, can invoke
runtime preparation through its hooks, and publishes running-game state to the
façade.

For UC-ONLINE2, launch diagnostics also summarize the recent append-only
`uc_online2.log` in the Windows temp directory or the game's Proton prefix.
The reader uses the launch time and the logged Steam API DLL path to attribute
entries to the current installation. It reports Photon local server, room and
relay milestones, hook and plugin compatibility errors, Bolt connection errors,
and selected EOS failures without copying the shared plugin log or its private
room names and account identifiers. If the DLL path marker falls outside the
bounded log tail, the unverified entries are skipped.

## Boundaries

Executable discovery specific to a source belongs in the plugin. Generic process
execution and tracking remain here. Proton and other platform environment setup
belong to `runtime/`; persistent game settings belong to `library/` and
`settings/`.

Do not add source IDs or installer heuristics to resolver or launcher code.
