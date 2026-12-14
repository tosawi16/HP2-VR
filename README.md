# HP2VR – VR mod for Harry Potter and the Chamber of Secrets (PC)

An experimental virtual reality mod for the 2002 PC game *Harry Potter and the Chamber of Secrets*,
running on **HP2 Extended** (the community-updated version of the game on the M212 engine).
Play the game in first person through your headset: look around with your head, walk with the stick,
and cast spells by pointing Harry's wand with your right controller.

[![Harry Potter and the Chamber of Secrets (2002) VR Mod](https://img.youtube.com/vi/dd3lI-rhm6U/maxresdefault.jpg)](https://www.youtube.com/watch?v=dd3lI-rhm6U)

## Features
- **True stereo, first person** from Harry's eyes; the view follows your headset.
- **Tracked hands**: Harry's own hands, with the wand in the right hand. On the left hand, grip and trigger close the fingers.
- **Wand aiming**: spells fly from the wand tip in the direction you point.
- **Comfort options** (in-headset VR Options menu): snap or smooth turning, walk speed, motion vignette,
  character height, standing or seated play.
- **Sprint**: click the left stick.
- **Flying Ford Anglia**: shown on a flat screen in the headset, steered by pointing the wand like a joystick.
- Menus, pause and cutscene moments use a flat screen with laser-pointer clicks.

## Requirements
- *Harry Potter and the Chamber of Secrets* (PC) with **HP2 Extended** installed (the game is not included).
- Windows 10 (1903+) or 11, SteamVR, a PC VR headset with two tracked controllers.
  Developed and tested only on a Quest 2 via SteamVR with an RTX 3060 laptop.

## Install
1. Back up your saves. Extract the `HP2VR` folder next to the game's `system` folder.
2. Start SteamVR, wake both controllers, run `HP2VR/Launch.cmd`.
   The first launch compiles the mod's script package with the game's own UCC.
3. Keep the game window in front, face forward and press **F8** to center.

## How it works
A small UnrealScript package draws both eyes into each game frame and tags it with the head pose it was drawn for.
A companion app (`HP2VR.exe`) captures the window and sends each eye to SteamVR with the matching pose,
and sends your controller input back to the game. Your game files on disk are not modified;
the launcher uses its own ini, and one rendering fix is applied in memory while the game runs.

## Known issues
- Experimental: expect rough edges and test on a copy of your saves.
- Thin black edges when turning your head quickly (the game runs at about 50 fps; SteamVR fills the gap).
- Boost and brake in the Flying Car still use the keyboard.

## Disclaimer
Fan-made and unofficial. Not affiliated with or endorsed by Warner Bros., EA,
or the HP2 Extended developers. Harry Potter is a trademark of Warner Bros. Entertainment.
Includes the OpenVR runtime library (see LICENSE-OpenVR.txt).
