# Nintendo Switch | Status for v1.02

[Install and play](README.md) | [Download UG Builder 58](https://github.com/Horraizer/nfsu_switch/releases/download/ports-58/UG-Builder-58.zip) | [Builder reference](builder/README.md)

## Builder 58

This kit includes the merged traffic changes for all three platforms.
It updates drag traffic preparation and the simulation before GO, including
events 29 and 78. Timing can still differ from the original games.
The Windows launcher checks for a newer complete release before opening.
Use `Build.cmd --offline` to stay on this edition.

## Traffic changes in v1.02

The traffic simulation now accounts for the starting order when setting
up drag races. It advances during the live lead-in and treats an immediate
restart separately. Crossing traffic also uses the next road cell and
the gap along the road when deciding whether to enter a junction.

Desktop tests compare the starting grid with the PC placement decisions
and GameCube observations. The cars can travel different distances by GO,
especially when the original game repositions a vehicle before the race.

The comparison covers race starts. It does not establish identical
traffic throughout a full race or confirm performance on hardware.

## What you can try

- **Go Underground** links events, tournaments, garage purchases,
  performance upgrades, reputation and magazine covers. The progression
  code covers the final event. A continuous console playthrough remains
  unverified.
- **Quick Race** lets you set up a car, course, traffic and opponents.
  Choose Free Run to practice. In two-player split-screen, choose
  Circuit, Sprint, Drag or Drift. Both drivers are human.
- **Router LAN** is experimental. Two Switch systems can create and
  join a room. See [LAN setup](docs/LAN_MULTIPLAYER.md) for the scope.
  This differs from playing on one console.
- **Display options** include road reflections, motion blur, speed units,
  540p and 720p. The 1080p option is for docked play.

## Evidence and open checks

| Area | What has been checked | What remains open |
| --- | --- | --- |
| Release program | Gameplay NRO packaging, embedded shaders and SD path | Launch and sustained frame pacing on a physical Switch |
| Racing | Host gameplay, replay and retail-data comparisons | Long sessions, crowded scenes and contact with rivals on device |
| Multiplayer | Local race setup and controls in the shared tests | Controller reconnection, two-console sessions and frame pacing on hardware |
| Add-on | Car, garage and audio conversion with the two Most Wanted sources | Listening and visual checks on the console |

See the [ports-50 test record](PROGRESS_50.md) for the earlier desktop
and SDK runs. Timing and memory measurements made on a PC do not measure
Switch frame rate.

## Windows setup

An installed PC copy of Underground alone needs only the Python standard
library for this kit's Switch path. For an original console source or the
optional car, run this from the extracted kit root after installing Python.

```bat
py -3.12 -m pip install -r Builder/builder/requirements.txt
```

PS2 Underground video conversion needs FFmpeg on PATH. Keep the kit's
`Programs/` folder intact so the helper can find the matching gameplay
NRO.

For PC archives, ZIP works directly. ISO and 7z need
7-Zip. Select the complete installed tree, including its data folders.
An installer alone is insufficient.

| Entry point | Purpose |
| --- | --- |
| Kit root `Build.cmd` | Start the local browser interface for the bundled programs |
| Kit `Builder/Build.cmd` | Open the classic desktop window for input checks and SDK settings |
| Source checkout `Web.cmd` | Start the same local helper with the kit layout available |
| Source checkout `Build.cmd` | Open the desktop window for a local source build |

Keep the terminal open. The dashboard talks to a Python helper on
`127.0.0.1`. Opening `index.html` directly skips that helper. Dragging in
an image makes a temporary local copy. The picker reads the original file.
Use the footer button to shut the helper down after the job.

## Where the data comes from

- The builder reads the selected Underground game. It preserves
  edition-specific car geometry, sound and movies. Three clips absent
  from the GameCube source stay absent. Reusing a populated destination
  can accidentally bring back files from another edition.
- Real Xbox checks used an extracted folder. Raw XISO coverage comes
  from synthetic reader fixtures. Other revisions, regions and modded
  data sets remain unverified.
- The optional M3 GTR uses either the verified Most Wanted (2005) HD
  PC installation or a plain PS2 USA Black Edition ISO. Each supplies its
  own mesh, textures and engine sounds. The garage adapter uses the chosen
  Underground edition. If both games come from consoles, you need
  no PC game files.
  The BMW leaves the original career rewards and Supra in place.
- The [builder guide](builder/README.md) lists the supported PC file
  identities. The kit includes port software and conversion tools.
  Your retail data, player profiles and generated game files stay private.

## If the game will not start

- **No game data.** Look for `sdmc:/nfsu/Cars/`. A second `nfsu/`
  level or game files inside the launcher directory will break the default
  layout. If you previously changed `sdmc:/config/nfsu_switch/assets.cfg`,
  check the configured data root.
- **Missing from the forwarder.** Verify the exact path
  `sdmc:/switch/nfsu-switch/NFSU_switch.nro`. Test the same file in
  Homebrew Menu in full application mode.
- **Controller picker keeps reopening.** Pair a complete controller
  for solo or LAN. A single sideways Joy-Con is for local split-screen.
  Release held menu controls before the countdown.

## Development archive

| Topic | Reference |
| --- | --- |
| Source build and data | [Switch toolchain](docs/SWITCH_BUILD.md), [asset layout](docs/SWITCH_ASSETS.md) |
| Race and rendering | [Switch race](docs/SWITCH_RACE.md), [renderer](docs/RENDERER.md), [performance work](docs/SWITCH_PERFORMANCE.md) |
| Campaign and customization | [Campaign](docs/CAREER_CAMPAIGN_FULL.md), [garage audit](docs/GARAGE_MENU_ORIGINAL.md) |
| Desktop diagnostics | [Race tools](docs/DESKTOP_RACE.md), [full probe command examples](docs/CLI_REFERENCE.md) |
| Project workflow | [Agent protocol](AGENTS.md), [work recovery](docs/WORK_RECOVERY.md) |

### Older releases

These notes describe the build named in each document. Use the
[current Windows setup](#windows-setup) for the input choices in 58.

- [December 7 tournament build](https://github.com/Horraizer/nfsu_switch/releases/tag/v0.2-tournament-20261207-r1),
  [changes and checks](docs/RELEASE_20261207.md) and
  [original installation guide](docs/GETTING_STARTED.md).
- [November 28 playthrough build](https://github.com/Horraizer/nfsu_switch/releases/tag/v0.2-playthrough-20261128)
  and [development notes](docs/RELEASE_20261128.md).
- [LAN r7 archive](https://github.com/Horraizer/nfsu_switch/releases/tag/v0.2-lan-r7)
  and [r7 changes](docs/RELEASE_0_2_LAN_R7.md). The
  [garage reference image](https://github.com/Horraizer/nfsu_switch/releases/download/v0.2-lan-r7/garage-unique-warning-pc.png)
  is a PC rendering.
- [Version 0.1](https://github.com/Horraizer/nfsu_switch/releases/tag/v0.1),
  [milestone notes](docs/RELEASE_0_1.md) and
  [early Switch capture](https://github.com/Horraizer/nfsu_switch/releases/download/v0.1/progress-switch-city.jpg).
  The image predates the current HUD and garage.

## Credits and licensing

This is an unofficial fan project with no affiliation with EA, Nintendo
or Sony. Need for Speed, its trademarks and the retail content belong to
their respective owners. The project distributes no retail game files.

The movie decoder includes adaptations from FFmpeg n7.1 under
[LGPL 2.1](third_party/ffmpeg-LGPL-2.1.txt). See the
[movie decoder attribution](docs/INTRO_MOVIES.md). The other project
source has no repository-wide license grant.
