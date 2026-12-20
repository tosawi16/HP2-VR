# HP2VR v0.08

Play *Harry Potter and the Chamber of Secrets* (2002, PC) in first person with SteamVR, tracked hands and a wand you aim with your right controller. This version targets **HP2 Extended** on the 64-bit M212 engine. Its VR rendering architecture is based on [The-Logeen/HP2VR](https://github.com/The-Logeen/HP2VR) and adapted for HP2 Extended.

**[Download HP2VR v0.08 for Windows x64](https://github.com/tosawi16/HP2-VR/raw/refs/heads/main/downloads/HP2VR-v0.08.zip)** · [Installation](#installation) · [Controls](#controls) · [Credits](#credits)

[![Watch the HP2VR gameplay video](https://img.youtube.com/vi/dd3lI-rhm6U/maxresdefault.jpg)](https://www.youtube.com/watch?v=dd3lI-rhm6U)

## What changed since v0.05

| Area | v0.05 | v0.08 |
| --- | --- | --- |
| Stereo rendering | The companion captured the game window. The default mode used two side-by-side portal views. | The game prepares the scene once. A Direct3D 11 hook draws both eyes at full window resolution and shares them directly with the companion. Window capture remains available as a fallback. |
| Head turns | Quick turns could reveal black borders. | The renderer uses extra pixels at the sides of each eye to reduce black borders. Both eyes keep consistent output textures as the turn starts and stops, reducing flashes of older frames. |
| Hands and scenery | Hands could shake while walking or briefly appear flat. Distant scenery could look unstable. | The camera and hands share the same movement timing. Improved stereo depth keeps hands in the scene and reduces shimmer around trees and torches. The distant Hogwarts sky has no artificial stereo offset. |
| HUD and shops | The portal view could miss elements drawn over the world. | The native HUD and subtitles appear in both eyes. Aim the wand at **Yes** or **No** to respond to a vendor. |
| Launcher and pause | The in-game menu had pointers, but the separate startup launcher still required a mouse. | Point either controller at **New Game**, **Load Game** or **Options** and squeeze its trigger. Press **B** on the right Touch or Index controller to send **Esc** in the game. |
| Controller support | The mod read controller buttons directly. | SteamVR Input adds editable bindings for Touch, Index and Vive. Use the right stick for spell lesson arrows, left X for duel spells and right A for broom boost on Touch. |
| Flying Car | The car sequence ran on a flat screen with wand steering. | VR mode skips this level automatically. To play it, use the normal game outside VR. |

The v0.08 package starts with smooth turning at 60°/s. To use the v0.05 default, select **Snap 30°** in **VR Options**. Tracked hands, wand casting, sprint and seated play are still available.

## Installation

You need **Harry Potter and the Chamber of Secrets for PC with HP2 Extended**, its UCC compiler, Windows 10 (1903 or newer) or 11, SteamVR, a PC VR headset and two tracked controllers. The game and HP2 Extended are separate downloads. Development and headset testing used a Quest 2 with SteamVR.

1. Back up your saves and close the game and HP2VR. When upgrading, rename your old `HP2VR` folder first. Keep a copy of `HP2VR.ini` if you want to carry over your settings.
2. Extract the [v0.08 ZIP](https://github.com/tosawi16/HP2-VR/raw/refs/heads/main/downloads/HP2VR-v0.08.zip) into the game directory. The two paths below must share the same parent folder.
   ```text
   HP2VR/Launch.cmd
   system/Game.exe
   ```
3. Start SteamVR, wake both controllers and run **HP2VR/Launch.cmd**. The first launch builds `HP2Controls.u` with the game's compiler. Use a writable game folder and run both programs as a normal Windows user.
4. Keep the launcher or game in the foreground and close the SteamVR dashboard. Face forward in your usual playing position and press **F8** to center the view.

If you used GitHub's **Code → Download ZIP** instead, rename the extracted repository folder to `HP2VR` and place it beside `system`. The ready-to-install ZIP above already has the correct folder name.

## Controls

| Input | Action |
| --- | --- |
| Either pointer + matching trigger | Select an item in the launcher or a supported menu. The left dot is blue and the right dot is gold. Release before selecting again. |
| Left stick / click | Walk and strafe / toggle sprint. Letting go of the stick ends sprint. |
| Right stick | Turn, or push in the indicated direction during a spell lesson. Return to center between arrows. |
| Right trigger | Hold to aim along the wand, then release to cast. |
| Right A / right B | Jump or boost on the broom / send Esc to open or close the game menu. |
| Left X | Cycle duel spells. |
| Left grip / trigger | Curl the last three fingers / curl the index finger. |
| F8 / F9 / F10 | Recenter / toggle side-by-side input for the flat screen / exit the VR companion. |

Button names above follow Touch. Rebind controls under **SteamVR → Controllers → HP2 VR**. If your controller has no B button, bind **Game menu (Esc)** to a free input. The keyboard Esc key still works.

The in-game main menu has a **VR Options** button in the upper left of the headset view. It controls snap or smooth turning, walking speed, movement vignette, height, and seated or standing play. Settings are saved in `HP2VR.ini`.

## Compatibility and troubleshooting

- This is an experimental, unofficial mod. Story cinematics and menus use a flat screen. Sword combat has no dedicated VR controls. Fast motion and streaming latency can still affect the edges of the view.
- If the launcher pointer moves but a click does nothing, give the launcher focus, close the SteamVR dashboard and press the trigger on the hand you are pointing with.
- If the game stays flat during normal walking, check `HP2VR.log` for **Full frames** and **Mode stereo OK**. For script compilation errors, check `UCC-build.log` and `system/UCC.log`.
- The launcher creates a separate `HP2ControlsVR.ini` and builds the mod's scripts. The companion loads `hp2vrhook.dll` into the running game for stereo rendering. The game and companion exchange control data over local UDP.
- To uninstall, close both programs. Remove the mod's `HP2VR` folder, its generated `HP2Controls` folder, `system/HP2Controls.u` and the generated `HP2ControlsVR.ini` files in `system` and the game's Documents folder. Keep your saves and original game files.

## Building from source

The ZIP includes prebuilt binaries. For development, use an x64 Visual Studio 2022 Developer Command Prompt with the Windows SDK in the mod folder.

```bat
cl /std:c++17 /EHsc /O2 /MT src\main.cpp src\openvr_api.lib ws2_32.lib user32.lib gdi32.lib d3d11.lib dxgi.lib dwmapi.lib windowsapp.lib /Fe:HP2VR.exe
cl /LD /O2 /MT src\hook.cpp d3d11.lib dxgi.lib user32.lib ws2_32.lib psapi.lib /Fe:hp2vrhook.dll
```

`src/test.cpp` covers controller logic, HUD placement, eye bounds, turn correction and frame tags. `src/hooktest.cpp` checks frame sharing, stereo and HUD rendering on a D3D11 device. The optional hand-pose generator expects your own `skHarryHandMesh.psk` alongside `src/hand/pose.py`. The prebuilt hand poses are included.

## Credits

Special thanks to **[The-Logeen/HP2VR](https://github.com/The-Logeen/HP2VR)** for the VR architecture behind this adaptation. Its in-process D3D11 frame sharing, full-frame stereo approach and inset native HUD informed the renderer for the x64 HP2 Extended engine. The spell lesson inputs and SteamVR action layout also draw on that project. See the [original MIT license](LICENSE-The-Logeen.txt).

Other references include the [HP2 UnrealScript sources](https://github.com/metallicafan212/HP2UScriptDecompile), [OpenVR](https://github.com/ValveSoftware/openvr) and [ReShade](https://github.com/crosire/reshade). The included Valve files are covered by the [OpenVR license](LICENSE-OpenVR.txt).

This fan project is unaffiliated with Warner Bros., EA and the HP2 Extended developers. Harry Potter is a trademark of Warner Bros. Entertainment.
