# Underground local builder | 50

Build a private copy for [Nintendo Switch](https://github.com/Horraizer/nfsu_switch),
[PS Vita](https://github.com/Horraizer/nfsu_vita) or
[New Nintendo 3DS](https://github.com/Horraizer/nfsu_3ds). The builder reads
the game files on your PC. It never uploads them. Do not commit or share
the output directory.

## First run on Windows

1. Install 64-bit Python 3.12 with the Python launcher and Tcl/Tk. Download
   or clone one port. Extract ZIP downloads first. Use short ASCII paths
   for the source, the game folders and output, for example D:/UG.
2. Double-click **Build.cmd**. **Python packages** installs the versions
   listed in builder/requirements.txt using pip. A virtual environment is
   recommended if you already use Python for other projects.
3. Choose the console, your **Underground** folder and your **Most Wanted**
   folder, ZIP or disc image. **Check inputs** actually runs the BMW
   converters. This button does not compile the game.
4. Choose the parent directory for the result. For a source build use
   **SDK folders** and set up the tools for that console as described below.
   To skip compiling the game, choose the matching trusted gameplay file
   under **Local build**. On 3DS you will still need the data converters
   and the RomFS tool.
5. Press **Build**. The builder creates a new UG-platform-50 folder,
   appending a number if needed. Wait for the Ready line. Only copy a
   finished directory to your device. Keep your existing saves.

If the selected console differs from the source checkout, a source build
requires Git and network access. The builder fetches the matching
ports-50 tag of the target repository into a temporary directory. Use
--source with a local copy of the selected repository to avoid that fetch.
The Vita source build can also obtain a pinned copy of libvita2d. Supply
its source directory in SDK folders for an offline build.

## Supported game files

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
- Most Wanted (2005), the matching PC installation. The converter requires
  the HD PC layout with speed.exe SHA-256
  b248271bf8eac8c9b283b8c95e3add672b713bf529b05f1780e58268493b9d06.
  It reads one car, the wing donors, the global file and five engine banks.
  Only the verified PC texture decoder runs inside Unicorn. The program
  never launches the Windows game. The application accepts a specific
  mesh format and garage index. A different donor can fail these checks.
- ZIP works directly. ISO and 7z require 7-Zip on PATH or in its standard
  Windows location. Archives must contain a single installed PC file tree.
  A setup program with embedded cabinets, a PlayStation 2 image or other
  console data cannot be used. No disc installation or patching is done.

## Console tools and installation

**Switch.** Use devkitPro MSYS2, devkitA64, libnx, deko3d, the shader
compiler, CMake, Ninja and Python. The MSYS2 root defaults to C:/msys64.
Use SDK folders or set NFSU_MSYS to the folder containing usr/bin/bash.exe.
The release target runs the NRO and shader checks. Copy both nfsu/ and
switch/ to the root of the card. Keep the exact path
switch/nfsu-switch/NFSU_switch.nro. Launch in full application mode.

**Vita.** Use Windows VitaSDK, native CMake, Ninja, libvita2d, and a local
GXP cache. The VITASDK and DRIVE_GXP fields are in SDK folders. To make
the cache, run this from the Vita checkout with VITASDK set.

    py -3.12 -B vita/package/build.py --shader-tool --output out/tool --work out/work

Follow vita/package/README.md in the Vita checkout. Run the shader tool
once on your own Vita using your installed shader compiler. Copy its GXP
files back to the PC. Neither that module nor game assets are distributed.
With a ready VPK this step is unnecessary. Merge output/ux0/data/nfsu
into ux0:data/nfsu. Transfer the separate NFSU-Vita.vpk and install with
VitaShell. The application ID is NFSUT0001.

**New 3DS.** Use devkitARM, libctru, Citro2D/3D, picasso, smdhtool,
3dsxtool and mkromfs3ds plus native MinGW-w64 C++20, CMake, Ninja, FFmpeg
and LZ4 (lz4-1.dll). Set DEVKITPRO to the native Windows SDK path. Keep
the host compiler, LZ4 and FFmpeg on PATH. A complete data conversion
performs substantial CPU work and needs extra space for temporary files.
See BUILD_SOURCE.md and sdtools/README.md in the 3DS checkout.
Merge the output 3ds/ folder into the root of the SD card. Launch
UGCareer50 in Homebrew Launcher. Keep the UGData, UGCareer31 and
SquareData/v2 directories. UGCareer31 contains road data. You do not need
the old UGCareer31.3dsx. Keep the UGCareer save directory separate.

## Command line

Use an absent output directory. Examples from the root of a checkout:

    py -3.12 -m pip install -r builder/requirements.txt
    py -3.12 -B builder/build.py --target switch --pc D:/UG --mw D:/MW.zip --check
    py -3.12 -B builder/build.py --target switch --pc D:/UG --mw D:/MW.zip --output D:/SD/Switch50
    py -3.12 -B builder/build.py --target vita --pc D:/UG --mw D:/MW --binary D:/Apps/NFSU-Vita.vpk --output D:/SD/Vita50
    py -3.12 -B builder/build.py --target 3ds --pc D:/UG --mw D:/MW --output D:/SD/3DS50
    py -3.12 -B builder/test_builder.py

Use --jobs 2 on a low-memory PC. If 3DS conversion fails, the builder saves
available stage logs and the manifest to a separate ug50-diagnostics-*
directory beside the intended output. Reports can contain local paths.
Keep them private or redact paths before sharing.

The optional --prepared switch for 3DS
can import a compatible converter staging directory as documented in
sdtools/README.md. A previous SD with only a packed RomFS is not this
staging directory. Input checks cover format and selected reference files.
They cannot demonstrate frame rate, save migration or behavior on a device.
