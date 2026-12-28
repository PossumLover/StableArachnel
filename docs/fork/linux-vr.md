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

## Quest 2 troubleshooting

If `adb devices` reports `unauthorized`, put on the headset and authorize the computer. When the prompt is missing, unplug the cable, switch Developer Mode off and back on in the Meta Horizon phone app, then reconnect at Quest Home. This restored the prompt on a Quest 2 during testing. Only grant persistent access on a trusted computer. See [Meta's ADB guide](https://developers.meta.com/vr/documentation/native/android/ts-adb/).

If your height is wrong, pause the game and open **Quick controls → Settings → Environment setup → Boundary → Set floor level**. Align the boundary floor with the real floor. Face forward and hold the right controller’s Meta or Oculus button to recenter. Restart the game if it still uses the previous height. See [boundary settings](https://www.meta.com/help/quest/463504908043519/) and [resetting your view](https://www.meta.com/help/quest/149215193811647/).

## Reset View in room-scale games

On Linux with native WiVRn and its libmonado v25 library, Sprout follows headset resets while a VR game runs. Pause, stand where you want the game’s center to be, face forward and hold the right Meta or Oculus button until the ring completes. Sprout copies changes in horizontal position and facing direction from the local floor to the room (STAGE). It keeps the existing floor height.

The room origin is shared by applications on that WiVRn session and can remain changed after the game exits. Sprout leaves it alone at launch. To disable this behavior for a game, add `SPROUT_WIVRN_RECENTER=0` before `%command%` in its launch options. If the native library is missing or inaccessible, the game still launches with its usual headset controls.

## Floor-level tracking

If a game places your viewpoint at floor level despite a correct Quest boundary, enable **Force floor-level tracking (WiVRn)** in its game settings. Sprout corrects the shared WiVRn LOCAL reference space during VR play and restores its previous vertical offset when the game closes. Enable this only for games that exhibit the problem.

For games with multiple launch modes that use the same executable, such as Waltz of the Wizard, choose the VR option in the launch menu or game settings. A desktop launch option can include its own screen-mode argument.
