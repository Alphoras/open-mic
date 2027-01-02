# Open Mic

A rhythm game inside GTA VI. Walk up to a stage, pick a song, and play it with Jason and Lucia, a band behind you and a
crowd in front.

![Jason and Lucia playing on the Key Lento stage at sunset](docs/stage.jpg)

- **Eight stages on the map**, each with a microphone icon
- **Four difficulties**, plus Watch, where the band plays by itself
- Long notes, streaks, overdrive with bursts of sparks, stars
- A live view of the song's length, the next star, accuracy, early and late hits, and your own best run
- Eight cameras that cut on the beat, and a crowd that cheers louder the better you play
- Controller and keyboard, with buttons you can choose yourself

> The files and folders are still called `festival`, the mod's first name.

For the experimental [Kerosene addon](#kerosene-addon-experimental), use the separate build and installation steps below.

## What you need

- GTA VI for PC, version 1.0.2.1
- A build with [VISE](https://github.com/letilav0/VISE), the script platform this mod runs on

VI Emotes is not needed. If you have it, it has to be 2.0 or newer (2.0.1 is the one tested).

## Install

Download the zip from the releases, close the game, and copy its `plugins` and `scripts` folders beside `vise_core.dll` (for
Tequila's native version: into its `native` folder). If you are asked about replacing `vi-emotes-pose`, skip it if
you have VI Emotes 2.0.1 or newer. If yours is older, update VI Emotes first. The README in the zip also says how to remove the mod.

### From this folder

With PowerShell 7:

```powershell
pwsh install.ps1 -Bin "<the folder that has vise_core.dll>"
```

`remove.ps1` takes everything out again, and only what the installer put there. `-Release` leaves out the tools for making the mod.

`build/festival.asi` has to be there first: see [Building it](#building-it).

## Kerosene addon (experimental)

This build targets GTA VI 1.0.2.1, [Kerosene](https://github.com/ACDevkit/Kerosene) addon API 1.4
and ViceHook 0.40.0 with ViceLuau. ViceHook hosts the audio and pose plugins through its VISE compatibility
layer. A separate VISE installation is unnecessary. Use one edition of Open Mic per folder.
The addon currently needs the bundled pose plugin, so choose a folder without a separate VI Emotes installation.

Close the game. In the launcher you want to use, find the folder containing **Kerosene.asi**, **ViceHook.dll**
and **ViceLuau.asi**. Copy the three ASIs from the root of the Kerosene zip there and merge its
`plugins` and `scripts` folders with yours. Repeat for each launcher you want to use.

On foot in free roam, stand near a purple stage marker or on flat ground. Choose
**Kerosene → Addons → Open Mic → Choose a song** and close Kerosene to see the song list.
**Leave** ends a show or closes the list. **Show stages** toggles the markers. The addon menu,
song list, settings and performance screens follow the Windows display language (Simplified Chinese
on Chinese Windows, English elsewhere). Song and artist names use the original metadata.
ViceLuau uses scalable system fonts with Chinese fallback and dark heart and star glyphs on selected
rows. The microphone image appears at the stage. The map uses purple markers.
Restart the game after a ViceHook plugin reload to reactivate the pose plugin.
During a song, a transparent, click-through Windows overlay draws notes, hold tails, beat lines
and hit flashes against the audio clock. The script still handles scoring and input timing.
The overlay hides when the game loses focus. If the overlay is unavailable, the script draws the notes.
In `ViceHook.log`, `HUD` measures script updates and `notes` measures overlay submissions per second.
`notes script` indicates the fallback. A game-only recording may miss the separate overlay.

### Build and install the addon from source

With PowerShell 7 and the C++ Build Tools 2022, point the build at the folder containing `kerosene_addon.h`.

```powershell
pwsh plugin/build.ps1 -KeroseneInclude "<Kerosene source>\include"
pwsh install.ps1 -Kerosene -Bin "<folder containing Kerosene.asi>"
```

Keep this checkout for removal. Run `pwsh remove.ps1 -Kerosene -Bin "<folder containing Kerosene.asi>"`
with the same path. Each installation has its own manifest. Removal keeps edited files and saved scores.
Use `pwsh tests/test_kerosene.ps1` to check installation in temporary folders, then
`pwsh tools/make_release.ps1 -Kerosene` and `pwsh tests/test_release.ps1 -Kerosene` to build and check the zip.

## Play

1. Go to a microphone on the map. Close by, a small one floats over the stage.
2. Hold **L2** (or the right mouse button) and look at the stage. The camera turns to it and the game's own prompt appears.
3. Press it and pick a song.

| | Controller | Keyboard |
| --- | --- | --- |
| Lanes | L2, L1, R1, R2 | D, F, J, K |
| Overdrive | Cross, Circle, Square or Triangle | Space |
| Pause or leave | hold D-pad down | hold Delete |

### Guitar controllers (experimental)

For guitars that Windows shows as an Xbox controller. Nobody has tried it with a real guitar yet, so tell us which one you have and
what works. Choose **Guitar** under **Settings** > **Controller buttons**.

- Green, red, yellow and blue are the lanes. Orange, or tilting the guitar up, starts the overdrive. Hold **Back** for the menu.
- Hold the frets and strum. Very quick notes on another fret need no strum if you hit the note before. A strum with the wrong
  frets, or with no note there, ends your streak.
- With **Strumming** off you only press the frets.

Use a mouse or a normal controller to get to the song page.

### Settings

Other layouts, your own buttons, note speed and both volumes are under **Settings** on the song page.

Glowing notes charge the overdrive. From half full you can start it: it doubles your points.

## Songs

The songs are the radio's, and there is nothing to set up. Open Mic reads them straight out of the `audio.rpf` of **your own
copy** of the game while you play. It only reads that file. Nothing is copied, and the download has no game music in it: only
the note charts and a list of where each song starts.

If your game has another version and the songs have moved, the mod searches the file for them once, in the background, and
remembers what it found. If the file cannot be read, the song page says why.

### Making new charts

Players do not need this. `tools/radio_songs.py` listens to the radio's songs and writes the charts. It needs Python with
NumPy and SciPy, ffmpeg, and OpenRAGE:

```powershell
$env:OPENRAGE = "<openrage.exe>"
$env:OPENRAGE_GAME_DIR = "<your game folder>"
python tools/radio_songs.py fill
```

The copies it makes in `songs/radio` are the game's music: keep them to yourself (git leaves them out). `songs/radio/places.txt` says where each song
lies in the game's file (number, start, size, the song's own number, its length). A new song without a line there is played
from its copy, on your PC only, and its sound never goes into a release.

## Building it

`plugin/build.ps1` makes `build/festival.asi` with Microsoft's C++ Build Tools 2022. `tools/make_release.ps1` then makes the zip for
players in `dist/`, and stops if anything is in it that does not belong there.

| Folder | What is in it |
| --- | --- |
| `plugin/` | `festival.asi`: reads the song from the game's file, plays it, knows which moment you are hearing, and stamps button presses with it |
| `scripts/` | The game side, in Luau. `festival.luau` is the mod; `lib/` has the stage, the screens and the meters |
| `clips/` | The band's movements and what makes them: `out/*.vian` are ready clips, `moves/*.moves` the four-bar pieces the plugin puts a song's own clips together from. The body motion it starts from comes out of the game and is not here (`mocap.py` takes it from your own copy) |
| `songs/` | `radio/`: a chart for each radio song and the list of where it lies in the game's file, without any music. `test_track/`: the track the timing is measured with; players do not get it |
| `tools/` | Makes the charts, the crowd's sounds and the pictures |
| `tests/` | Everything that can be checked without the game |
| `third_party/` | VI Emotes' movement plugin, unchanged, with its licence |

`tests/run_all.ps1` runs every check. It plays whole songs against a stand-in for the game and needs a build with VISE
(`OPENMIC_BIN`) and VISE's source (`VISE_SOURCE`).

## Credits

Crowd sounds by Gregor Quendel (CC BY 4.0), movement plugin from VI Emotes (MIT), letters in Roboto (Apache 2.0), Barlow Condensed and Lexend (both OFL 1.1). Body movement is adapted from the game's own animations. Links and
licences are in [CREDITS.txt](CREDITS.txt).

The mod's own code is under the [MIT licence](LICENSE). That does not cover the work of others listed in the credits, or the body movement
adapted from the game's animations.

Open Mic is a fan project. It is not made, supported or approved by Rockstar Games or Take-Two Interactive.
