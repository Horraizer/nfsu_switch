# ![Need for Speed Underground for Nintendo Switch](art/switch.svg)

**[Download UG Builder 56 for Windows (ZIP)](https://github.com/Horraizer/nfsu_switch/releases/download/ports-56/UG-Builder-56.zip)** | [Release page](https://github.com/Horraizer/nfsu_switch/releases/tag/ports-56) | [Status and limits](STATUS.md)

Race on the handheld screen or dock the Switch and play head-to-head.
This experimental native port of **Need for Speed Underground (2003)**
uses a C++ engine and deko3d renderer. The career, garage, Quick Race
and Free Run all use data from your own copy.

**Switch** | [PS Vita](https://github.com/Horraizer/nfsu_vita) | [New 3DS](https://github.com/Horraizer/nfsu_3ds) | [Builder guide](builder/README.md)

## Bring your own game

**The kit contains no retail game files.** Choose one Underground edition.
The builder converts your files locally on Windows. Keep the output private.

| Underground (2003) | Choose this input |
| --- | --- |
| PC 1.4 USA, English | Installed folder containing `Cars`, `Global` and `Tracks` |
| PlayStation 2 USA | `SLUS_208.11` ISO |
| GameCube USA | `GNDE69` ISO or GCM |
| Original Xbox | `45410047` extracted folder containing `default.xbe` |

**Optional BMW M3 GTR.** For Quick Race and New Game+, select your
[matching Most Wanted PC installation](builder/README.md) or the
PS2 USA Black Edition ISO (`SLUS_213.51`). Either works independently
of the Underground source. Leave this row empty for the standard roster.

## Build on Windows

The kit includes the gameplay NRO. You can use it without the Switch SDK.

1. Install **64-bit Python 3.12** with the Python launcher and Tcl/Tk.
   Extract the full kit to a short ASCII path such as `D:/UG56`.
2. For a console source or the optional BMW, install the
   [converter packages](STATUS.md#windows-setup).
3. Run **Build.cmd** at the kit root. Keep the console window open.
   If the browser stays closed, open the printed `127.0.0.1` address.
4. Choose Underground, optionally add Most Wanted, then select
   **Switch**. Use the file picker for large images.
5. Pick an SD folder or ZIP and an output parent outside the kit and games.
   Start the build. Wait for completion, then open `UG-switch-56` or
   extract the finished ZIP.

## Install on Switch

1. Back up `sdmc:/switch/nfsu-saves/`. Use a fresh `nfsu/` data folder
   when changing editions or removing the BMW.
2. Copy **both** `nfsu/` and `switch/` from the result to the SD root.
   Check these paths before ejecting the card.

   ```text
   sdmc:/nfsu/Cars/
   sdmc:/nfsu/Global/
   sdmc:/switch/nfsu-switch/NFSU_switch.nro
   ```

3. Open Homebrew Menu in **full application mode** and start
   `NFSU_switch.nro`. Keep the exact spelling for the forwarder.
   For a first run, try **Quick Race** with a stock car.

## Driving with a full controller

| Action | Input |
| --- | --- |
| Steer or change lanes in Drag | Left stick or D-pad |
| Accelerate / brake or reverse | ZR / ZL |
| Handbrake / nitrous when fitted | B / hold A |
| Shift up / down in Drag or manual | Right stick up / down |
| Camera / look back | X / hold right stick button |
| Previous / next song | L / R |
| Horn / reset when available | Hold Y / Minus |
| Pause / resume | Plus |
| Confirm / back in menus | A / B |

**Two players on one Switch** can choose **Multiplayer**, then
**Quick Race / Split Screen**. Pick a horizontal or vertical split. A sideways Joy-Con
uses SR for gas and SL for braking. See the
[split-screen controls](docs/SWITCH_RACE.md#quick-race-split-screen)
for shifting. Solo and [experimental LAN](docs/LAN_MULTIPLAYER.md)
require a full controller or paired Joy-Con.

## Project notes

[Switch source build](docs/SWITCH_BUILD.md) | [Campaign](docs/CAREER_CAMPAIGN_FULL.md) | [Development archive](STATUS.md#development-archive)

Physical console performance and save migration remain unverified for this release.
[Report a problem](https://github.com/Horraizer/nfsu_switch/issues) with your edition, build and steps.
Keep game files, saves and personal details out of reports.

Unofficial fan project, unaffiliated with EA or Nintendo. The game and trademarks
belong to their respective owners. See [credits and licensing](STATUS.md#credits-and-licensing).
