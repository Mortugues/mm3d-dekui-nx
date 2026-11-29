# DekUI for Nintendo Switch

DekUI's single-screen Majora's Mask 3D, running natively on a Switch with homebrew
(Atmosphère). It is DekUI's mod merged into Dekopon, the Switch port of Azahar.

> **Status: early port.** This build has not yet been tested on hardware by its authors.
> Expect rough edges; please report what you find.

## What you need

- A Switch that runs homebrew (Atmosphère + the Homebrew Menu).
- **Majora's Mask 3D, USA version 1.1**, as a **decrypted `.3ds` or `.cci`** dump of a game
  card you own. This is the same requirement as desktop DekUI. Other regions, revisions,
  CIA installs and compressed (`.z3ds`/`.zcci`) files are refused, because DekUI's
  patches are written for that exact game code.
- About 1.5 GB free on the SD card (game, DekUI's files, shader cache).

## Install

1. Copy `dekui.nro` to `sdmc:/switch/dekui/dekui.nro`.
2. Copy your game to `sdmc:/switch/dekui/roms/` (any file name). DekUI also finds it in
   `sdmc:/switch/dekopon/roms/`, `sdmc:/roms/`, `sdmc:/3ds/`, next to `dekui.nro`, or at
   the top of the SD card.
3. Start the Homebrew Menu **through a game** (hold **R** while launching any game), not
   from the Album. General homebrew advice: emulators need the full memory that mode gives.
4. Open **DekUI**. Like desktop DekUI, it goes straight into Majora's Mask 3D.

The first launch checks your game and builds DekUI's files from it. A progress screen
shows while this runs (about a minute); later launches start immediately. Nothing from the
game is uploaded or shipped: DekUI's files are rebuilt from your own copy and verified.

## Starting and quitting

- If DekUI can't use your game, it says why instead of starting: not found, encrypted,
  compressed, a different version, or an incomplete copy, with the file it looked at.
  **A** looks again, **X** opens the game library, **B** exits.
- Quitting from DekUI's settings, or **Quit DekUI** in the Emulator menu, closes the app,
  as quitting desktop DekUI does.
- **Hold L** while DekUI starts to open Dekopon's game library instead (other games,
  emulator-wide options). In the library, **+ and − together close the app**: that is
  Dekopon's exit shortcut, shown at the bottom of its screen.

DekUI keeps everything in `sdmc:/switch/dekui/`, separate from any Dekopon install.

## Opening DekUI's settings

Press **+ and − together** (Start and Select). Press them together again, or B, to close.
A **three-finger tap** on the screen also opens and closes it.

In Majora's Mask, + and − open DekUI's settings instead of Dekopon's quick menu. The quick
menu (save states, controller mapping, cheats, quit) is the **Emulator menu**
button at the bottom of DekUI's settings. A lone + or − reaches the game a moment late
(80 ms), so pressing one slightly before the other doesn't open the pause screen.

Only the 3DS top screen is ever shown: DekUI moves everything from the bottom screen onto
it (map, items, notebook), as desktop DekUI does. The Emulator menu's screen layout options
are hidden while DekUI runs.

While the settings are open they take over the controls and the game receives no input:

| Button | Action |
|---|---|
| D-pad / left stick | Move between items; left/right adjusts sliders |
| A | Select, toggle, or start editing a value |
| B | Back out of a drop-down, popup or edit; **at the top level, close the menu** |
| L / R | Previous / next tab |
| Right stick | Scroll |
| + and − together | Close the menu |

Touch works too: **tap** to press a button, **hold** briefly then drag to move a slider,
**swipe** to scroll.

Whether the game pauses while the menu is open follows Dekopon's **Pause In Quick Menu**
option (off by default, so HUD changes preview live; note the in-game clock keeps running).

## Differences from desktop DekUI

- Single-screen layout is enforced for Majora's Mask 3D; R3 layout cycling, screen swap and
  the touch pointer are disabled while it runs. Other games keep your layout.
- The game's touchscreen is not used (as on desktop).
- Controller mapping and cheats are in Dekopon's quick menu, opened by **Emulator menu** (or
  DekUI's "Configure controller" button).
- Async GPU emulation is turned off for Majora's Mask 3D: DekUI reads game state while
  drawing.
- LSFG frame generation is not included; DekUI has its own 60 FPS interpolation.
- Dekopon's in-app updater is disabled. Update by copying a new `dekui.nro`.

## Performance

The Switch's CPU is far slower than a PC, so DekUI on Switch starts at **Graphics → Frame
rate → Original** (the game's 30 FPS) with **Hardware shaders** on. Desktop DekUI's default,
60FPS CPU interpolation, runs every vertex shader on the CPU and is far too heavy here.

- If Original runs well, **60FPS GPU interpolation** is the lighter 60 FPS mode, but it
  hitches while shaders compile. Avoid the CPU mode: it also turns Hardware shaders off,
  and they stay off until you tick them again after switching back.
- Keep **Internal resolution** low: 1x is the 3DS's own resolution, 2x looks sharper on the
  Switch screen and costs more GPU time.
- **Remember compiled shaders** reduces hitches over time; the first visit to each area
  stutters while its shaders compile.
- An overclock with sys-clk is the usual next step if busy areas still drop below 30.

## Troubleshooting

- **"Unsupported game"**: the dump isn't a clean decrypted USA v1.1. Re-dump the card.
- **"The game file is encrypted"**: decrypt it first (desktop DekUI needs the same).
- **Settings or layouts look wrong after an update**: your edited files are kept; delete
  `sdmc:/switch/dekui/load/mods/0004000000125500/` to rebuild DekUI's game files on the next
  launch (your saves are elsewhere and are not touched).
- Logs are in `sdmc:/switch/dekui/log/`.
