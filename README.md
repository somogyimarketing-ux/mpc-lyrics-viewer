# Lyrics (by GeorgeRain)

Shows your lyrics, chord charts and notes on the MPC touch screen while you play.
Put plain `.txt` files on your drive, pick one, and scroll through it with the data wheel.
It is an effect: audio passes through unchanged, so you can put it on any track.

Free, MIT licence. Version 1.2.0.

## Requirements
- An MPC with MPC OS 3.10.1 or later (tested on an MPC Key 37).
- Preferences > Enhancements (Beta): turn on **Enable Enhancements** and **External Plugin Support**.
- Also runs on the MPC Sample as a Knob FX (firmware 1.4.0 or later), with the three knobs only.

## Where to put your lyrics
- A folder called `Lyrics` at the top of your drive, next to the `VST2 Plugins` folder, or
- `Content/Lyrics` inside the plugin folder.

New files show up by themselves within a few seconds. Up to 1000 files are listed.

## Using it
**LYRICS page**
- Turn the data wheel (or Q-Link 13) to scroll.
- The SCROLL tile shows which lines you are looking at, e.g. `1-32 of 120`.

**FILES page**
- Tap a file to open it. Q-Link 14 also steps through the files.

**Font sizes** (Q-Link 15): every size shows two columns.

| Font   | Lines on screen |
|--------|-----------------|
| Small  | 2 x 16 = 32     |
| Medium | 2 x 12 = 24     |
| Large  | 2 x 9 = 18      |

In Program/Track Q-Link mode, Q-Links 1, 2 and 3 are Scroll, File and Font.

The open file, font size and scroll position are saved with your project.

## Tips and limits
- Lines longer than 31 characters wrap onto the next row, so short lines read best.
- Text is shown as plain ASCII: accents are removed (e.g. "Arvizturo" for "Árvíztűrő"), curly quotes and
  dashes become plain ones, and other symbols show as `?`. Files in UTF-8 or Windows-1252 both work.
- Very long files are cut off after about 500 lines.

## Install
Copy the `GeorgeRain - VST - Lyrics` folder into the `VST2 Plugins` folder on your MPC's drive, then
restart the MPC. It appears as **Lyrics** under External Plugins. See INSTALL.txt for details.

## Changes
- 1.2.0: up to 1000 files in the list (was 128); the File knob and the FILES page reach every file.
- 1.1.2: renamed to "Lyrics" so the full name shows in the effects rack.
- 1.1.0: Medium and Large fonts now also show two columns.
- 1.0.0: first release.

## For developers
Built with the MPC Plugin SDK framework (`framework/`, MIT, Copyright inMusic Brands, Inc.).
Source: `src/LyricsViewer.cpp`; the touch screen layout is hand-written in `skins/`.

- Build: `.\build.ps1` (needs [Zig](https://ziglang.org)); output in `build/GeorgeRain - VST - Lyrics/`.
- Or copy this repo into the SDK's `plugins/` folder and run `python tools/build.py plugins/<folder>`.
- `test/screen_test.cpp` loads a native Windows build and prints the screen for each font size.

## Licence
MIT, see `LICENSE`.
