# Launching VR games on Linux

Sprout checks the selected launch option, executable and arguments. A single VR launch option is enough for a game with a generic executable, such as Maestro. For a game with both desktop and VR targets, choose the VR option.

## WiVRn

Connect the headset before pressing Play. For a Quest over USB, follow the [WiVRn wired setup](https://github.com/WiVRn/WiVRn/blob/v26.11/README.md#troubleshooting) and authorize the PC inside the headset. The server and client need compatible versions. Windows OpenVR games under Proton also need an OpenVR adapter such as xrizer. See [WiVRn’s OpenVR notes](https://github.com/WiVRn/WiVRn/blob/v26.11/docs/steamvr.md).

Sprout checks the active OpenXR runtime symlink and honors explicit runtime overrides in the resolved launch environment. When WiVRn is active, Sprout skips automatic SteamVR startup. Merely installing WiVRn leaves SteamVR startup unchanged.

For a native WiVRn installation with xrizer under `/opt/xrizer`, a per-game launch option can select both explicitly. Check the paths on the host first.

```text
VR_OVERRIDE=/opt/xrizer XR_RUNTIME_JSON=/usr/share/openxr/1/openxr_wivrn.json %command%
```

The VR launch log should show that Sprout skipped SteamVR. Check that WiVRn reports an active session. A process ID alone only confirms that Sprout started the game. If a Quest sleeps during setup, wake it and check that WiVRn is open before retrying Play.
