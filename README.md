# ![Need for Speed Underground for Nintendo Switch](art/switch.svg)

**[Download UG Builder 58 for Windows (ZIP)](https://github.com/Horraizer/nfsu_switch/releases/download/ports-58/UG-Builder-58.zip)** | [v1.02 release notes](https://github.com/Horraizer/nfsu_switch/releases/tag/ports-58) | [Status and limits](STATUS.md)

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
   Extract the full kit to a short ASCII path such as `D:/UG58`.
2. For a console source or the optional BMW, install the
   [converter packages](STATUS.md#windows-setup).
3. Run **Build.cmd** at the kit root. Keep the console window open.
   If the browser stays closed, open the printed `127.0.0.1` address.
4. Choose Underground, optionally add Most Wanted, then select
   **Switch**. Use the file picker for large images.
5. Pick an SD folder or ZIP and an output parent outside the kit and games.
   Start the build. Wait for completion, then open `UG-switch-58` or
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

<details>
<summary>Developer tools and nfsu_probe command examples</summary>

## Run

Developer diagnostic examples use your own data and separate build outputs.
They do not replace the Switch application or prove console performance.
Replace the example retail paths with your installation. The complete option
explanations remain in [CLI_REFERENCE](docs/CLI_REFERENCE.md).

```sh
build/nfsu_probe summary X:/Games/NFSU
build/nfsu_probe asset-check X:/Games/NFSU
build/nfsu_probe asset-check F:/nfsu --set stock-car
build/nfsu_probe chunks X:/Games/NFSU/Cars/240SX/GEOMETRY.BIN 64
build/nfsu_probe meshes X:/Games/NFSU/Cars/240SX/GEOMETRY.BIN
build/nfsu_probe obj X:/Games/NFSU/Cars/240SX/GEOMETRY.BIN build/240sx.obj
build/nfsu_probe textures X:/Games/NFSU/Cars/240SX/TEXTURES.BIN
build/nfsu_probe pack-set X:/Games/NFSU/GLOBAL/GLOBALB.BUN
build/nfsu_probe export-textures X:/Games/NFSU/Cars/240SX/TEXTURES.BIN build/tex tga
build/nfsu_probe export-textures X:/Games/NFSU/Cars/240SX/TEXTURES.BIN build/dds dds
build/nfsu_probe texture-bindings X:/Games/NFSU/Cars/240SX/GEOMETRY.BIN X:/Games/NFSU/Cars/240SX/TEXTURES.BIN
build/nfsu_probe car-parts X:/Games/NFSU/Global/GLOBALB.BUN 240SX
build/nfsu_probe stock-parts X:/Games/NFSU/Global/GLOBALB.BUN 240SX X:/Games/NFSU/Cars/240SX/GEOMETRY.BIN X:/Games/NFSU/Cars/BRAKES/GEOMETRY.BIN X:/Games/NFSU/Cars/PLATES/GEOMETRY.BIN
build/nfsu_probe track-region X:/Games/NFSU/Tracks/STREAML1RB.BUN 23015540 178268 X:/Games/NFSU/Tracks/STREAML1RB_1210.BUN
build/nfsu_probe stock-scene X:/Games/NFSU/Global/GLOBALB.BUN 240SX A X:/Games/NFSU/Cars/240SX/GEOMETRY.BIN X:/Games/NFSU/Cars/BRAKES/GEOMETRY.BIN X:/Games/NFSU/Cars/PLATES/GEOMETRY.BIN --place-wheels
build/nfsu_probe track-objects X:/Games/NFSU/Tracks/STREAML1RB.BUN 23011344 4168 23015540 178268
build/nfsu_probe track-visibility X:/Games/NFSU/Tracks/STREAML1RB.BUN 23011344 4168 450 20 -80 900 20 -80 --far 60
build/nfsu_probe track-zones X:/Games/NFSU/Tracks/TRACKB1301.lzc
build/nfsu_probe track-zones X:/Games/NFSU/Tracks/TRACKB1301.lzc 0 -1200
build/nfsu_probe track-scene X:/Games/NFSU/Tracks/STREAML1RB.BUN 23015540 178268 23011344 4168 --texture X:/Games/NFSU/Tracks/STREAML1RB_1210.BUN --order material-group
build/nfsu_probe track-render X:/Games/NFSU/Tracks/STREAML1RB.BUN 23015540 178268 23011344 4168 --texture X:/Games/NFSU/Tracks/STREAML1RB_1210.BUN --order material-group --out build/shots/region.tga
build/nfsu_probe track-budget X:/Games/NFSU/Tracks/STREAML1RB.BUN 23015540 178268 23011344 4168 --texture X:/Games/NFSU/Tracks/STREAML1RB_1210.BUN --order material-group --repeat 9
build/nfsu_probe track-probe X:/Games/NFSU/Tracks/STREAML1RB.BUN 23015540 178268 23011344 4168 --texture X:/Games/NFSU/Tracks/STREAML1RB_1210.BUN
build/nfsu_probe track-probe X:/Games/NFSU/Tracks/STREAML1RB.BUN 23015540 178268 23011344 4168 --texture X:/Games/NFSU/Tracks/STREAML1RB_1210.BUN --eye 450 20 -80 --look-at 900 20 -80 --view-far 60 --limit 2
build/nfsu_probe track-probe X:/Games/NFSU/Tracks/STREAML1RB.BUN 23015540 178268 23011344 4168 --texture X:/Games/NFSU/Tracks/STREAML1RB_1210.BUN --mesh TRSABC_ROAD_CHOP14 --screen-scale 120
build/nfsu_probe track-collision X:/Games/NFSU/Tracks/TRACKB1210.lzc
build/nfsu_probe track-collision X:/Games/NFSU/Tracks/TRACKB1210.lzc 783 -8.5
build/nfsu_probe track-contact X:/Games/NFSU/Tracks/TRACKB1003.lzc
build/nfsu_probe track-contact X:/Games/NFSU/Tracks/TRACKB1003.lzc 904.24 -94.76
build/nfsu_probe track-contact X:/Games/NFSU/Tracks/TRACKB1003.lzc 904.24 -94.76 56.5 944 -74 56.5
build/nfsu_probe car-placement X:/Games/NFSU/Global/GLOBALB.BUN 240SX
build/nfsu_probe vehicle-sim mixed --handling X:/Games/NFSU/Global/GLOBALB.BUN
build/nfsu_probe vehicle-tuning X:/Games/NFSU/Global/GLOBALB.BUN
build/nfsu_probe drive-replay --demo --root X:/Games/NFSU --render-every 120 --out build/shots/drive
build/nfsu_probe race-events X:/Games/NFSU/Global/GLOBALB.BUN X:/Games/NFSU/FrontEnd/FrontB.lzc
build/nfsu_probe track-whole X:/Games/NFSU/Tracks/STREAML1RA.BUN X:/Games/NFSU/Tracks/TRACKB1003.lzc 1003 --texture X:/Games/NFSU/Tracks/TEX1003TRACK.BIN --texture X:/Games/NFSU/Global/INGAMEB.BUN --texture X:/Games/NFSU/Global/GLOBALB.BUN
build/nfsu_probe race-route X:/Games/NFSU/Global/GLOBALB.BUN X:/Games/NFSU/FrontEnd/FrontB.lzc X:/Games/NFSU/Tracks/TRACKB1003.lzc 1 --drive forward
build/nfsu_probe race-timing X:/Games/NFSU/Global/GLOBALB.BUN X:/Games/NFSU/FrontEnd/FrontB.lzc X:/Games/NFSU/Tracks/TRACKB1003.lzc 1 --drive forward
build/nfsu_probe vehicle-track X:/Games/NFSU/Global/GLOBALB.BUN X:/Games/NFSU/FrontEnd/FrontB.lzc X:/Games/NFSU/Tracks/TRACKB1003.lzc 1 wall
build/nfsu_probe vehicle-track --proving-ground leave
build/nfsu_probe track-stream-path X:/Games/NFSU/Tracks/STREAML1RA.BUN X:/Games/NFSU/Tracks/TRACKB1003.lzc 1003 --hand-path 1003 --texture X:/Games/NFSU/Tracks/TEX1003TRACK.BIN --texture X:/Games/NFSU/Global/INGAMEB.BUN --texture X:/Games/NFSU/Global/GLOBALB.BUN
build/nfsu_probe part-markers X:/Games/NFSU/Cars/240SX/GEOMETRY.BIN exhaust
build/nfsu_probe body-skin-inputs 240SX --source car-textures X:/Games/NFSU/Cars/240SX/TEXTURES.BIN --source car-vinyls X:/Games/NFSU/Cars/240SX/VINYLS.BIN --source other X:/Games/NFSU/Cars/TEXTURES.BIN --target-texture DUMMY_SKIN1 --vinyl 0 TRIBAL5 16 no-remap --doorline plain --base 200 30 30 128 --assemble
```

</details>
