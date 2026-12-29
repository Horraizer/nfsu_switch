# Local console data preparation

For an SD build use **Build** as described in [README](README.md).
This separate experiment imports parts of three USA releases for testing
on the host. It does not produce a game, replace a save, install anything or
include the bonus car. Do not copy its output to an SD card.

1. Open **Builder/Build.cmd** in the portable kit, or **Build.cmd** in a
   source checkout, with Python 3.12 installed. Select your Underground
   source. See [inputs](CONSOLES.md) for the supported editions and layouts.
   Leave Most Wanted blank. Choose a writable parent outside the source.
2. Use **Catalog only** for a quick check of the common data and career
   tables. No SDK, FFmpeg or SciPy is needed. The Xbox texture
   converter needs NumPy in all modes. Use **Python packages** first
   for Xbox, including a catalog or movie-free conversion.
3. **Prepare data** also imports cars, courses, vehicle sounds, menu effects,
   countdown cues and available movies. Install **Python packages**. For
   PS2, add FFmpeg to PATH or select its location in the GUI. Use an SSD
   with room for the expanded files and a temporary disc image for 7z.
4. Look for PROBE_ONLY.json in the new UG-catalog or UG-console-data
   directory. It lists the edition, file sizes, movie metadata and omitted
   paths. A failed conversion discards its staging area. Existing output is
   never reused. Keep the results local.

The same commands from the source root, using a fresh destination each time:

```powershell
py -3.12 -B builder/prepare_console.py --source $ps2Image --out D:/UG/catalog --catalog-only
py -3.12 -B builder/prepare_console.py --source $gcImage --out D:/UG/courses --skip-movies
py -3.12 -B builder/prepare_console.py --source $xboxFolder --out D:/UG/host
```

For a single-image 7z, the preparer uses 7-Zip once to write the entire
disc to a temporary file with a fixed name. It removes that copy on exit.
The movie-free CLI path skips FFmpeg and SciPy. It still prepares the
front-end effects and preserves edition-specific entries. This diagnostic
path omits the extra streamed audio banks used by **Build**.
Xbox still requires NumPy. The programs
use the selected source alone. The converter normalizes the supported tuning
tables to the layout used by the port. It never fills absent assets from a
second installation. The GameCube disc does not provide the complete PC
movie list. The diagnostic result cannot establish gameplay compatibility.
