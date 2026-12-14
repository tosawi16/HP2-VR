# HP2 VR 0.05

**0.05:** chests, trees and other meshes no longer show over nearer walls. The engine sets a PostRender flag while the HUD is drawn, and the renderers then draw meshes with Z compressed to 1/8 so HUD meshes stay in front; the eye portals are drawn in PostRender too. HP2VR.exe patches the running game in memory (not on disk) so DrawPortal clears that flag while it draws the world (src/portalfix.h). HP2VR.log says "Portal depth fix: active", or why it was not applied (an Engine.dll build other than HP2 Extended's is left alone). Known issue: thin black edges when turning the head quickly, from SteamVR reprojection at about 50 game frames a second; drawing wider than the lenses was tried and made it worse.

**0.04:** Flying Car (flat screen): point the right controller like a joystick to steer; 30° left, right, up or down from your F8 forward is a full turn. Boost and brake stay on the keyboard.

**0.03:** the launcher runs the game uncapped without VSync (FrameRateLimit=0, UseVSync=False, as in the game's own Game.ini). Sequential mode tags each frame with the eye it was really drawn from (the eyes were swapped).

**0.02: Harry's own hands with finger poses.** The right hand holds the wand in a fist; on the left hand grip closes the middle, ring and little fingers and the trigger closes the index. The poses are baked from HPModels.skHarryHandMesh by src/hand/pose.py (python src/hand/pose.py all writes HP2Controls/Models/*.psk). The spell starts at the wand tip. Clicking the left stick toggles sprint (1.6x walk speed); a second click or letting go of the stick ends it.

**0.02 speed:** frames are taken with Windows Graphics Capture (about 1 ms instead of 25 ms for a desktop copy, also on hybrid laptops), head poses are predicted by the measured game lag so SteamVR's reprojection shows less black at the edges when turning, and the motion vignette is a head-locked overlay. HP2VR.log prints a Speed line every 10 s while playing. Sequential=1 in HP2VR.ini (test): the game's own view draws the left and right eye on alternate frames instead of two portals, because portals draw meshes (chests, trees) over nearer walls; half the frame rate per eye, scenes keep the portals. Sequential=0 goes back (the default: the game runs at about 52 frames a second here, CPU-bound, so sequential eyes get about 26 each and flicker). Tried without effect on the portals: depth clears, FOV, portal size and actor, NumAASamples=1, SceneNodeHack, and D3D9Drv (same result, so the engine's portal drawing is at fault, not the renderer).

**0.01: same-frame stereo, first person.** Every game frame holds both eyes side by side (two portal views of the scene from your real eye positions), so the eyes always match. A tag in the top 8 rows tells HP2VR.exe which head pose the frame was drawn for; it submits both halves to SteamVR with that pose. The view is first person from Harry's eyes and follows the headset; the game camera no longer orbits Harry. The FOV follows the measured HP2 Extended widening (window aspect / (4/3) across) and the headset's real lens tangents. One-liners, in-engine cutscenes and special moves (climbing) stay in VR; menus, pause, death and the Flying Car use the flat screen. Short level loads and fades keep the last VR frame instead of switching to 2D. The right trigger is the left mouse button (aim and cast with the wand). Keep the game window visible and in front: frames are captured from the desktop.

0.3.0 fixed the crash "General protection fault! AInternetLink::Tick <- AUdpLink::Tick" after loading a level. The game's 64-bit IpDrv.dll reads its resolve pointer as 8 bytes, whose upper half is the DataPending flag that RMODE_Manual sets when a packet is left unread; VRLink now uses RMODE_Event, and HP2VR.exe sends the next packet only after the game's reply. The companion's output goes to HP2VR/HP2VR.log.

**0.2.1 fixes:** the launcher now writes HP2ControlsVR.ini both to system/ and to the M212 user folder (Documents/Harry - Coding Evolved), because a relative -ini= could be resolved there and the engine then silently used a copy of Default.ini, so UCC never compiled IpDrv/HP2Controls ("No files for folder" lines ending at M212Share). Class sources are re-synced and rebuilt on every update, UCC output is checked for the HP2Controls section, and two UnrealScript compile errors were fixed (IK_LeftMouse, CM_CutScene/CM_FlyingCar enum syntax).

Experimental Windows x64 companion and UnrealScript mod for HP2 Extended with the M212 engine. Requires SteamVR, a PC-connected headset, two tracked controllers, and the game's UCC compiler. The original game is not included.

## Start

1. Use a local copy of the game and back up saves. Close the game and any older HP2VR session. If upgrading, rename the old HP2VR folder before extracting. Version 0.2 builds a separate HP2Controls package and leaves the older HP2Motion package alone.
2. Extract HP2VR next to the game's system folder. You should have HP2VR/Launch.cmd and system/Game.exe under the same parent folder.
3. Start SteamVR and wake both controllers. Run Launch.cmd. The first launch builds HP2Controls.u with UCC. If it fails, check the first error in HP2VR/UCC-build.log and system/UCC.log. The launcher uses a separate HP2ControlsVR.ini derived from Default.ini, written to system/ and to Documents/Harry - Coding Evolved/. If UCC-build.log ends at M212Share without an HP2Controls section, send UCC-build.log, system/UCC.log and Documents/Harry - Coding Evolved/UCC.log.
4. Keep the game window visible and focused. Close the SteamVR dashboard. Face forward in your normal posture and press F8 to center. Repeat after changing posture. Stop if the view feels uncomfortable.

## Main menu

The game menu appears on a fixed 2D screen. Aim the blue left or gold right dot and squeeze that controller's trigger once to click. Release before selecting again. VR Options is added at the upper left of the headset view. It is drawn by the companion and will not appear on the PC monitor. The game's other buttons receive clicks through its menu system. Pause and other 2D moments use the flat screen with pointer input disabled.

## VR Options

Point and tap to cycle a setting. Changes save immediately in HP2VR.ini. Select Back to return.

| Setting | Choices | Default |
| --- | --- | --- |
| Turning | Snap 15°, 30°, 45° or smooth 60°/s, 100°/s | Snap 30° |
| Walk speed | 40%, 55%, 70%, 85%, 100% | 70% |
| Motion vignette | Off, Low, Medium, High | Medium |
| Character height | Tap the left half to lower or right half to raise by 5 cm, from 120 to 200 cm | 150 cm |
| Play mode | Standing or Sitting | Standing |

Character height changes the eye line and both tracked hands together. Harry's collision size stays unchanged. The scale is approximate. Standing follows your vertical head motion. Sitting holds the chosen eye line steady, preserves hand positions relative to your head and brings the right pocket upward and forward toward your lap. F8 resets the reference pose without resetting your preferences.

## Gameplay

| Input | Action |
| --- | --- |
| Left stick | Walk and strafe. Eight directions use the game's default W/A/S/D bindings. Stick deflection scales speed. |
| Right stick left or right | Turn. For snap turning, return the stick to center before turning again. |
| Right A | Jump once per press during normal walking. |
| Right trigger | Left mouse button: hold to aim the spell with the wand, release to cast. The wand is always in the right hand. |
| F8 / F9 / F10 | Recenter / toggle side-by-side input / close the companion. Exit the game separately. |

The vignette darkens the edges during movement and turning. Spell targeting is the game's own: while the trigger is held the game camera points down the wand. Duels, sword combat and Flying Car have no VR controls. Use the game's regular controls for other actions.

## Compatibility and diagnostics

- SteamVR legacy OpenVR mappings must expose both sticks, triggers, right A and grip. If the controllers are unresponsive, check those bindings. Movement relies on default W/A/S/D. Launch both programs at the same privilege level.
- The companion reads the foreground Game.exe window, sends movement keystrokes and exchanges poses and menu state over local UDP port 27942. No port forwarding is needed. If the display remains flat during ordinary walking, check the UCC build, game configuration and local UDP availability.
- Frames are captured from the desktop, so the frame rate is bounded by the monitor refresh, and fast head turns show edges filling in late. Head rotation is reprojected by SteamVR; head translation is not. Tested with a 1920x1080 window on a Quest 2 (log line "Headset eye tangents"). The game's HUD and subtitles are hidden under the VR views. Numpad 4/6 and 2/8 fine-tune the view size and height (FovPct / AspectPct in HP2VR.ini, 100 = measured model). Canted-display headsets (e.g. Pimax) are not corrected.
- The flat screen (menus, untagged frames) is a fixed screen in the room; HP2Stereo.fx and F9 apply only to it.
- The two hands use the same mesh, mirrored for the left; it is an open hand and does not close around the wand. Finger tracking is unavailable. Height does not resize Harry's body. Camera placement, movement, hand alignment, gesture targeting, controller mappings, menu clicks and the shader require in-game verification.
- To uninstall, close both programs and remove only the files created for this release, namely HP2VR, HP2Controls, system/HP2Controls.u, system/HP2ControlsVR.ini and Documents/Harry - Coding Evolved/HP2ControlsVR.ini. Start Game.exe normally.

## Verification and source

The 0.02 companion was built with MSVC 2022: `cl /std:c++17 /EHsc /O2 /MT src\main.cpp src\openvr_api.lib ws2_32.lib user32.lib gdi32.lib d3d11.lib dxgi.lib dwmapi.lib windowsapp.lib /Fe:HP2VR.exe` (sh src/build.sh with Zig 0.13 may also work, untested since 0.3.0). The stereo math, eye bounds and frame tag (fades included) are covered by src/test.cpp: run g++ -std=c++17 src/test.cpp -o test and then ./test. HP2Controls 0.02 compiles with this game's UCC with 0 errors and 0 warnings. Tested in game with SteamVR and a Quest 2: stereo, head tracking, FOV and spell casting; hands and finger poses; climbing and level-load fades are not yet confirmed.

References include [HP2 scripts](https://github.com/metallicafan212/HP2UScriptDecompile), [OpenVR](https://github.com/ValveSoftware/openvr) and [ReShade](https://github.com/crosire/reshade). See LICENSE-OpenVR.txt for the included Valve files.
