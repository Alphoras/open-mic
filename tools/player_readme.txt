Open Mic {VERSION}
A rhythm game inside GTA VI: go to a stage, pick a song and play it with Jason and Lucia.


WHAT YOU NEED

- GTA VI for PC, version 1.0.2.1
- A build with VISE. Open Mic was tested in Tequila 1.1.0 (native version) with VISE 1.2.2 and nowhere else.


INSTALL

1. Close the game.
2. Find the folder that has vise_core.dll and a "plugins" folder in it. For Tequila's native version that is the folder
   "native" inside Tequila's own folder.
3. Extract the zip there, so that its "plugins" and "scripts" folders merge with the ones you have. Never replace the whole
   folders: your other mods are in them.
4. Start the game and go to a microphone on the map.

To check: vise.log in that folder says "festival: plugin {VERSION} ready". The songs are read from your game, so there is nothing
else to download.

To update, close the game and extract the new zip over the old files. Your scores and settings stay.

You do not need VI Emotes for this mod. If you have it, it has to be 2.0 or newer, or the band cannot move: update it first if
yours is older. Then, if Windows asks whether to replace vi-emotes-pose.asi or vi-emotes-pose.ini, choose to skip them.
Updating Open Mic without VI Emotes, it does not matter what you choose.


PLAY

At a stage, hold L2 (or the right mouse button), look at it and press the button that is shown.

              Controller                            Keyboard
Lanes         L2, L1, R1, R2                        D, F, J, K
Overdrive     Cross, Circle, Square or Triangle     Space
Pause, leave  hold D-pad down                       hold Delete

Other buttons, note speed and both volumes are under Settings on the song page.
Glowing notes fill the overdrive. From half full you can start it, and it doubles your points.

The mod learns your timing: if the first song feels a little early or late, play on.

You cannot start a song while the police are after you, or on a mission.

GUITAR CONTROLLERS (EXPERIMENTAL)

Nobody has tried this with a real guitar yet. It is meant for guitars that Windows shows as an Xbox controller.

1. Use a mouse or a normal controller to go to a stage and open the song page.
2. Open Settings and set Controller buttons to "Guitar (experimental)". A "Strumming" row then appears below it.

Lanes         green, red, yellow, blue
Overdrive     orange, or tilt the guitar up
Menus         strum to move, green to select, red to go back
Pause, leave  hold Back

Strumming is on at first: hold the frets and strum. Very quick notes on another fret do not need a strum if you hit the note
before. A strum with the wrong frets, or with no note there, ends your streak. With Strumming off you only press the frets.
Whammy does nothing yet.

If you try it, please tell me: which guitar and adapter you have, whether all five frets, the strum bar and the tilt work, and whether
Back opens the menu. Also send me the lines with "guitar:" in them from vise.log.


SONGS

There is no music in this download. Open Mic reads the radio's songs from your own copy of the game while you play, and never
changes the game's files. If they cannot be read, the song page says why.


REMOVE

Close the game and delete these from the same folder:

  plugins\festival.asi
  scripts\festival.luau
  scripts\festival                         (the whole folder)
  scripts\lib\festival_...                 (every file that starts with festival_)
  scripts\vi_emotes\poses\fest-...         (every file that starts with fest-)
  scripts\.data\festival...                (your scores and settings)
  README.txt

If you do not use VI Emotes, also plugins\vi-emotes-pose.asi and plugins\vi-emotes-pose.ini.
The files are called "festival" because that was the mod's first name.

If the game was closed during a song, start it once more before you remove the mod: it then turns the game's sound back on.
Otherwise the game can stay silent, and the Windows volume mixer does not show why.


CREDITS

See scripts\festival\CREDITS.txt.
Open Mic is a fan project. It is not made, supported or approved by Rockstar Games or Take-Two Interactive.
