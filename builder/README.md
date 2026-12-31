# Underground local builder 58

**[Download UG-Builder-58.zip for Windows](https://github.com/Horraizer/nfsu_switch/releases/download/ports-58/UG-Builder-58.zip)**

One kit builds a private copy for [Nintendo Switch](https://github.com/Horraizer/nfsu_switch),
[PS Vita](https://github.com/Horraizer/nfsu_vita) and
[New Nintendo 3DS](https://github.com/Horraizer/nfsu_3ds). Supply your own
Underground game files. Conversion runs locally. Keep the generated SD
folder or ZIP private.

## Start with the Windows kit

1. Extract the entire release ZIP to a short ASCII path such as `D:/UG58`.
   Keep `Builder`, `LocalSources` and `Programs` together. Choose the
   release ZIP for the six gameplay programs the browser uses. GitHub's
   source archives provide the code to build them.
2. Install 64-bit Python 3.12 with the Windows launcher and Tcl/Tk. Check
   [additional tools](#tools-for-conversion) for your games and target.
3. Double-click the outer **Build.cmd**. Keep its window open. If no tab
   appears, open the printed `http://127.0.0.1` address, including its
   port, on this computer. The Python helper runs the converters and
   native file pickers. Opening `index.html` alone cannot start them.
4. Choose your Underground source. Leave the BMW row blank for the standard
   game, or select your compatible Most Wanted copy. Choose a target and
   either a folder ready to copy to the SD card or a ZIP.
5. Select an output parent outside both games and the kit. Start the build
   and wait for completion. The result is named `UG-switch-58`,
   `UG-vita-58` or `UG-3ds-58`, with `.zip` for an archive. An existing
   name gets a numbered suffix. Extract ZIPs before installation.
6. Use the button at the bottom of the page to quit the helper. It also
   exits after 15 minutes without a connected page or running job.

Use the file picker for large disc images. Dragging an image or archive
creates a temporary local copy until you clear that field or quit. An
archive label identifies the container only. The build checks the contents.
Allow room for temporary files as well as the result. ZIP creation keeps
the staged folder until the archive is complete.

### Updates

On startup the packaged browser and desktop launchers check the latest
public release of Horraizer/nfsu_switch. The same Windows kit serves all
three targets. Only the release request and any newer ZIP go over the
network during this check. File paths and game data stay on the computer.
An update loads the programs, source trees and converters together.
The launcher checks the ZIP against GitHub's SHA-256 before unpacking
a private copy. It caches the ZIP under Updates and leaves the installed
files in place. If the check or download fails, the console reports the
installed version it is using. To skip the check, run `Build.cmd --offline`
or set `UG_BUILDER_OFFLINE=1`. This also selects local platform sources for
compilation. Install dependencies separately before working offline.

The normal build uses the latest published gameplay code. Unreleased
commits require the development toolchain. For PC input, clear Local
build in the packaged desktop launcher to fetch and compile the selected
platform's current main branch. The log prints the exact commit. An
explicit --source, a developer checkout or offline mode retains local
control. Console inputs always use the matching verified programs.

### Which file should I run?

| Location | Browser | Desktop |
| --- | --- | --- |
| Extracted release kit | `Build.cmd` or `Builder/Web.cmd` | `Builder/Build.cmd` |
| Individual source checkout | `Web.cmd` with local programs | `Build.cmd` |

The browser uses the existing programs and makes no source downloads.
From a checkout it looks for `Programs` beside the checkout. A nested
`LocalSources/vita` or `LocalSources/3ds` checkout uses the same kit root.
Each checkout keeps its own `builder/platform.txt` for the default target.
Use the desktop interface or CLI for a PC source build without a local
program.

## Tools for conversion

| Input or target | What to prepare |
| --- | --- |
| Installed PC Underground or ZIP to Switch or Vita, no BMW | Python and the kit |
| [Console Underground](CONSOLES.md) or New 3DS | Packages in [requirements-3ds.txt](requirements-3ds.txt) |
| PS2 Underground | Also put FFmpeg on PATH for movie conversion |
| Optional BMW from PC or PS2 Most Wanted | [requirements.txt](requirements.txt), including the packages above |
| Installed PC tree in ISO or 7z, or a supported console image in 7z | 7-Zip on PATH or in the standard Windows location |
| New 3DS, including builds with the supplied program | Native GNU C++20, CMake, Ninja, FFmpeg and LZ4 on PATH, plus devkitPro tools. Set DEVKITPRO to your Windows devkitPro directory. See [installation](#console-tools-and-installation). |

For a one-time online package install, run the appropriate command from
the kit's `Builder` folder or a checkout. The second command covers the
first.

    py -3.12 -m pip install -r builder/requirements-3ds.txt
    py -3.12 -m pip install -r builder/requirements.txt

For offline installation, **Python packages** in the kit's desktop
interface asks for a local folder of Python wheels. Select the BMW donor
first if you need its dependencies.

## Classic desktop interface on Windows (Builder/Build.cmd)

1. Open the desktop launcher from the table above. Use short ASCII paths
   for the source, game folders and output, especially for New 3DS.
2. Select a target console and your
   **Underground source**. Use **Folder** for an installed PC copy or the
   extracted Xbox folder with default.xbe. Use **Archive / image** for a
   PC archive or a console image. **Inspect** identifies Underground alone.
   Inspection lists the targets verified for the selected console edition.
   It needs no SDK or output folder. **Catalog only** and
   [Prepare data](CONSOLE_PREP.md) are separate desktop diagnostics.
3. Leave **Most Wanted** blank for the standard game on any target.
   The BMW can come from PS2 Black Edition or the supported PC game.
   The garage matches the selected Underground edition. For PS2 Underground
   choose the FFmpeg bin folder under **SDK folders** if needed.
4. Choose the parent directory for the result. For a source build use
   **SDK folders** and set up the tools for that console as described below.
   To skip compiling the game, choose the matching trusted gameplay file
   under **Local build**. On 3DS you will still need the data converters
   and the RomFS tool.
5. Press **Build**. The builder creates a new `UG-<platform>-58` folder,
   appending a number if needed. Wait for the Ready line. Only copy a
   finished directory to your device. Keep your existing saves.

## Programs and source editions

**Check inputs** verifies the chosen game data without building a program
or publishing an SD folder. For a verified console pair, this includes the
full conversion in temporary storage. Allow time and free space for cars,
tracks, sound banks, streams and movies. A single-image 7z also needs room
for the extracted disc. **Build** always starts again from the original.

The window fills **Local build** on startup and when you change platforms.
For D:/Kit/Builder/Build.cmd, keep the following paths under D:/Kit.

| Target | Source | Local program |
| --- | --- | --- |
| Switch | All verified sources | Programs/NFSU_switch.nro |
| Vita | All verified sources | Programs/NFSU-Vita.vpk |
| New 3DS | PC | Programs/UGCareer50.3dsx |
| New 3DS | PS2 | Programs/ps/UGCareer50.3dsx |
| New 3DS | GameCube | Programs/gc/UGCareer50.3dsx |
| New 3DS | Xbox | Programs/xb/UGCareer50.3dsx |

For New 3DS, leave **Local build** at the kit's Programs folder for
automatic selection. The builder checks the source again each time.
You can also choose an individual file. A console input requires a local
gameplay program verified for that exact edition and target. A mismatched
program stops the build. These checks run on the computer during staging.
Use the programs from the same kit. The PC route accepts custom PC builds
and rejects known console-specific 3DS programs, including retired releases.

The console converter retains edition-specific geometry, audio and movies.
It derives FrontEnd/Tunnel.bin from the selected edition's front-end bank.
GameCube lacks three movies found on the other editions. Those slots stay
absent. Start with an empty destination on the card so another edition's
files cannot fill those slots. Keep saves separate. For console inputs on
New 3DS use the matching local 3DS source checkout with edition-aware
converters. The builder creates fresh grids and RomFS data each time.

## PC source builds

For a PC input, clear the **Local build** field to compile from source.

An explicit --source path takes priority. In offline mode the builder uses this
checkout for its own console. For another console it looks beside this
checkout in LocalSources/switch, LocalSources/vita or LocalSources/3ds.
For example, `D:/Kit/Builder/Build.cmd` uses `D:/Kit/LocalSources/3ds`.
A nested checkout also finds the main source in `Builder`. In the offline
kit a missing source stops the build. Provide a matching checkout with
`--source`. Set `DRIVE_VITA2D_SOURCE` to a local libvita2d source tree
for an offline Vita compilation.

Outside a kit, a PC build for another target can use Git to fetch
the current main branch of the target repository into temporary storage if no local
source exists. A standalone Vita source build can also download its pinned
libvita2d files. Game files always come from the selected local inputs.

## Supported game files

- [Console Underground](CONSOLES.md) supports the USA PS2 SLUS_208.11 ISO,
  GameCube GNDE69 ISO or GCM, and an extracted original Xbox 45410047
  folder containing `default.xbe`. Only synthetic images have exercised
  the Xbox XISO reader. Other regions and revisions remain unverified.

- Underground (2003), PC 1.4 USA, English. Choose the directory containing
  Cars, FrontEnd, Global, Languages, Movies, Sound, SNDSTREAMS, SpeechStreams,
  Tracks and fx. The allow-list is [assets.txt](assets.txt).
  The builder checks Global/GLOBALA.BUN, Global/GLOBALB.BUN and
  FrontEnd/FrontB.lzc against the supported reference set in build.py.
  The supported GLOBALA.BUN has SHA-256
  1502d9305f37e51503d4c4e57cae32890059497ac450feee6d72b50323568953.
  Other editions and backups may differ even with the same version label.
  The New 3DS application build also checks Global/INGAMEB.BUN.
  A backup file, mod loader or Windows executable is not copied to the SD.
  Without Most Wanted the builder creates no BMW packs or Addons folder.
  Copying a new result over an existing installation leaves any old
  optional files on the card. Use a fresh data folder for a clean install.
- Optional Most Wanted PS2 USA Black Edition, SLUS_213.51. Select the
  original uncompressed ISO. Only the required M3 files are read. No PC
  installation of either game is needed for a console Underground source.
  Body, textures, vinyl, garage parts and engine are converted locally.
- Optional Most Wanted (2005), the matching PC installation. The converter requires
  the HD PC layout with speed.exe SHA-256
  b248271bf8eac8c9b283b8c95e3add672b713bf529b05f1780e58268493b9d06.
  It reads one car, the wing donors, the global file and five engine banks.
  Only the verified PC texture decoder runs inside Unicorn. The program
  never launches the Windows game. The application accepts a specific
  mesh format and garage index. A different donor can fail these checks.
- Both PC inputs accept a ZIP directly. ISO and 7z require 7-Zip on PATH
  or in its standard Windows location. Keep archive paths ASCII for
  7-Zip. Use one complete installed PC tree, optionally inside a wrapper
  directory. The builder streams only files on its lists into temporary
  storage, with fixed destination names. Allow about 1.4 GB of temporary
  space for an Underground archive check. No setup program or archived
  executable is launched. Installers and nested archives are unsupported.

## Console tools and installation

**Switch.** To compile the application use devkitPro MSYS2, devkitA64,
libnx, deko3d, the shader compiler, CMake, Ninja and Python. The MSYS2
root defaults to C:/msys64.
Use SDK folders or set NFSU_MSYS to the folder containing usr/bin/bash.exe.
The release target runs the NRO and shader checks. Copy both nfsu/ and
switch/ to the root of the card. Keep the exact path
switch/nfsu-switch/NFSU_switch.nro. Launch in full application mode.

**Vita.** To compile the application use Windows VitaSDK, native CMake,
Ninja, libvita2d and a local GXP cache. The VITASDK and DRIVE_GXP fields
are in SDK folders. To make
the cache, run this from the Vita checkout with VITASDK set.

    py -3.12 -B vita/package/build.py --shader-tool --output out/tool --work out/work

Follow vita/package/README.md in the Vita checkout. Run the shader tool
once on your own Vita using your installed shader compiler. Copy its GXP
files back to the PC. Neither that module nor game assets are distributed.
With a ready VPK this step is unnecessary. Merge output/ux0/data/nfsu
into ux0:data/nfsu. Transfer the separate NFSU-Vita.vpk and install with
VitaShell. The application ID is NFSUT0001.

**New 3DS.** For data conversion use devkitPro with 3dsxtool and
mkromfs3ds plus native MinGW-w64 C++20, CMake, Ninja, FFmpeg and LZ4
(lz4-1.dll). Compiling the application also needs devkitARM, libctru,
Citro2D/3D, picasso and smdhtool. Set DEVKITPRO to the native Windows SDK path. Keep
the host compiler, LZ4 and FFmpeg on PATH. A complete data conversion
performs substantial CPU work and needs extra space for temporary files.
See BUILD_SOURCE.md and sdtools/README.md in the 3DS checkout.
Merge the output 3ds/ folder into the root of the SD card. Launch
UGCareer50 in Homebrew Launcher. Keep the UGData, UGCareer31 and
SquareData/v2 directories. UGCareer31 contains road data. You do not need
the old UGCareer31.3dsx. Keep the UGCareer save directory separate.

## Command line

Run from the kit's `Builder` folder or a source checkout. Use a new output
directory. Inspect one source without selecting a
target or supplying any other game, then check or build your chosen target.
The existing --pc option also accepts original console inputs. For a
console input, choose a target listed by --inspect. The examples assume
the selected pairs and programs are present in your kit.

    py -3.12 -B builder/build.py --inspect D:/UG.iso
    py -3.12 -B builder/build.py --target switch --pc D:/UG-PS2.iso --check
    py -3.12 -B builder/build.py --target switch --pc D:/UG-PS2.iso --output D:/SD/PS2-Switch
    py -3.12 -B builder/build.py --target vita --pc D:/UG-Xbox --output D:/SD/Xbox-Vita
    py -3.12 -B builder/build.py --target 3ds --pc D:/UG-GC.gcm --source D:/Kit/LocalSources/3ds --output D:/SD/GC-3DS
    py -3.12 -B builder/build.py --target switch --pc D:/UG.zip --check
    py -3.12 -B builder/build.py --target switch --pc D:/UG --binary ../Programs/NFSU_switch.nro --output D:/SD/Switch58
    py -3.12 -B builder/build.py --target vita --pc D:/UG.7z --binary ../Programs/NFSU-Vita.vpk --output D:/SD/Vita57
    py -3.12 -B builder/build.py --target 3ds --pc D:/UG --binary ../Programs --output D:/SD/3DS58
    py -3.12 -B builder/test_builder.py
    py -3.12 -B builder/test_kit54.py

For PC Underground the CLI compiles the application if you omit `--binary`.
For a console input it selects a verified local program automatically.
To include the BMW, pass `--mw` to both the check and the build. For
example, to use two PS2 discs from the local kit, run from `Builder`.

    py -3.12 -B builder/build.py --target switch --pc D:/UG.iso --mw D:/MW.iso --check
    py -3.12 -B builder/build.py --target switch --pc D:/UG.iso --mw D:/MW.iso --output D:/SD/UG58

Use `--jobs 2` on a low-memory PC. If 3DS conversion fails, the builder saves
available stage logs and the manifest to a separate `ug58-diagnostics-*`
directory beside the intended output. Reports can contain local paths.
Keep them private or redact paths before sharing.

The --prepared and --reuse-grids options are exclusive to the PC input.
The optional --prepared switch for 3DS
can import a compatible converter staging directory as documented in
sdtools/README.md. A previous SD with only a packed RomFS is not this
staging directory. Input checks cover format and selected reference files.
They cannot demonstrate frame rate, save migration or behavior on a device.
