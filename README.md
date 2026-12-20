# FPS & TPS Bypass: a Geometry Dash mod (Geode)

For Geode 6.1.0 and Geometry Dash 2.2091 (macOS, Windows, iOS, Android).

## Build it without installing anything (GitHub)

1. Create a new GitHub repository and upload everything in this folder,
   including the hidden `.github` folder.
2. Open the **Actions** tab. The "Build Geode Mod" workflow runs by itself
   (or click **Run workflow**).
3. When it finishes, open the run and download **Build Output**. Unzip it to get
   `player.fps-tps-bypass.geode`.
4. In Geometry Dash, open Geode, then the settings, then **Install From File**,
   and pick the `.geode` file. Or copy it into the `geode/mods` folder.

## Build it locally on a Mac

Install the Geode CLI and SDK (https://docs.geode-sdk.org/getting-started/),
then run this in the folder:

    geode build

## iOS

The same build makes the iOS version. The **Build Output** download from step 3
contains one `.geode` file that works on macOS, Windows, iOS and Android.

1. Get `player.fps-tps-bypass.geode` onto your iPhone or iPad, for example with
   AirDrop or iCloud Drive into the Files app.
2. In Geometry Dash with Geode, open Geode, then the settings, then
   **Install From File**, and pick the file. Restart the game.

On iOS:
- **TPS** works the same as on Mac, up to 10000.
- **FPS** can't go past your screen's refresh rate, because iOS draws through
  the screen's display link. The mod caps it at 120 (ProMotion screens); on a
  60Hz screen you get 60. Setting it lower, such as 30, can save battery.
- Phones have less cooling than a Mac, so start lower: 480 to 1000 TPS.

## Recommended settings for a 60Hz Mac (M-series)

- FPS: 240 to 1000. Past that you gain little on a 60Hz screen and the Mac runs hotter.
- TPS: 480 to 2000 for most levels. Go higher only if the game still runs at full speed.

## How it works

- **FPS**: sets the game's frame interval to 1/FPS. On macOS it also turns off
  V-Sync and switches the game to its timer-based loop, since frames are
  otherwise locked to the display's refresh rate. Turning the setting off puts
  back the game's own frame rate and V-Sync settings.
- **TPS**: the game normally rounds each frame's time to 1/240 s ticks. The mod
  keeps its own clock instead and runs one game update per 1/TPS tick, with
  object visibility only worked out on the last tick of each frame (the
  expensive part). After a lag spike it simulates at most 1/20 s of catch-up,
  so the game slows briefly instead of freezing.

## Make it yours

Change `id` and `developer` in `mod.json` to your own name, for example
`yourname.fps-tps-bypass`.
