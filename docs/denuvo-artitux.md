# Denuvo compatibility with Artitux (Linux)

Sprout can start Windows games through [Artitux](https://github.com/Lumice/artitux),
a separate AGPL-3.0 preload runtime for Wine and Proton. Artitux keeps the CPU
profile, CPUID responses, Wine shared data and syscalls that Denuvo "Reflex" and
Artifact-protected releases check, without changing Proton or the game files.

Sprout does not bundle or relicense Artitux. It installs the upstream release on
request into `~/.local/bin/artitux` and `~/.local/share/artitux/`, runs its
`--check` report, and uses the wrapper as a command prefix in front of the
Proton launch.

## Setup

1. Open **Settings → Launch → Denuvo compatibility (Artitux)**.
2. Press **Install Artitux** (the pinned release is currently `1.1.10`).
3. Press **Check requirements** and fix any `FAIL` row. UMIP, CPUID faulting and
   per-process `XCR0 = 0x7` (VBS 2.0) can be provided by the
   [Artitux kernel module](https://github.com/Lumice/artitux/blob/main/kmod/README.md).
   Press **Install kernel module** to download the pinned module sources
   (SHA-256 verified), build them with DKMS for the running kernel and enable
   them at boot. The action asks for administrator authorization through
   `pkexec`, and needs `make`, DKMS and the matching kernel headers. On Secure
   Boot systems the module must be signed (MOK) before the kernel will load it.
4. On CachyOS with AVX-512 (x86-64-v4 / znver4) packages, press
   **Generate sysroot** for VBS 2.0 games. Rebuild it after NVIDIA driver updates.
5. Turn on **Use Artitux by default for games marked DRM**, or override it per
   game in **Game settings → Denuvo runtime (Artitux)** (`Default` / `On` / `Off`).
   Sprout reuses the catalog's existing `DRM` marker (the DRM badge) instead of
   running a second Denuvo detector.

## Launch behaviour

With the global setting on, `resolveLaunch()` wraps Proton launches for games
the catalog marks `DRM`; a per-game `On` or `Off` override always wins. The final
Proton command is wrapped after user launch options are applied:

```text
artitux [mangohud|gamescope ...] <proton> waitforexitandrun <game.exe> ...
```

This keeps the existing `LD_PRELOAD` and wrapper order intact. Artitux prepends
its own library to `LD_PRELOAD`, arms the kernel module when available and then
`exec`s the command. Native Linux games are never wrapped. If Artitux is enabled
for a game but its wrapper is missing, the launch stops with a notice instead of
starting unprotected. The launch log records `Denuvo runtime: Artitux`, and the
written `launch-*.replay.sh` reproduces the wrapped command.

## Notes

- Artitux is a command prefix; Sprout uses the system `/bin/bash` to run the
  upstream installer and reads the `artitux --check` output for the status rows.
- Kernel module sources are stored under the Sprout app-data directory in
  `artitux/kmod-v1.1.10/` and are checked against the pinned release's SHA-256
  hashes before every install or removal.
- The kernel module status row reports `Loaded` (`/sys/module/artitux_kmod`),
  `Installed (not loaded)` (`/etc/modules-load.d/artitux.conf`) or `Not installed`.
  Removing it asks for authorization and refuses while a tracked game is using it.
- Updating the pinned Artitux version means updating the version, URL and kernel
  module hashes in `src/core/runtime/artitux_service.cpp`.
- `SPROUT_ARTITUX_WRAPPER` can point development builds at a different wrapper.

## Live tests

`core_flow_tests` has two Linux integration tests that are skipped by default because
they download Artitux and modify the current user or system:

```bash
SPROUT_ARTITUX_LIVE_TEST=1 ./core_flow_tests artituxLiveInstallCheck
SPROUT_ARTITUX_LIVE_TEST=1 SPROUT_ARTITUX_LIVE_SYSROOT=1 ./core_flow_tests artituxLiveInstallCheck
SPROUT_ARTITUX_LIVE_KMOD=1 ./core_flow_tests artituxLiveKernelModule
SPROUT_ARTITUX_LIVE_KMOD=1 SPROUT_ARTITUX_LIVE_KMOD_REMOVE=1 ./core_flow_tests artituxLiveKernelModule
```

The kernel module test normally expects the desktop polkit prompt (or a passwordless
test environment where `pkexec` can run without a terminal).
