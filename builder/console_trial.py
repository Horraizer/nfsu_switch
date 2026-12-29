"""Offline diagnostics. Export a subset of console data for host probes, never an SD kit."""
import argparse
import json
from pathlib import Path
import tempfile

import console_source
import banks


def _single(texture):
    def convert(data):
        if len(data) < 8:
            raise ValueError("Truncated texture pack")
        n = 8 + int.from_bytes(data[4:8], "little")
        if n == len(data):
            return texture(data)
        tail = b"\x00\x00\x00\x00\x00\x10\x00\x00" + bytes(4096)
        if data[n:] != tail:
            raise ValueError("Unexpected data after texture pack")
        return texture(data[:n]) + tail
    return convert


def _track_table(data):
    # The streaming probe accepts raw TRACKB, but the starting crowd loader
    # always decodes JDLZ. Wrap only the final relocated directory.
    import world
    if not data or len(data) + (len(data) + 7) // 8 + 17 > world.MAX_TABLE:
        raise ValueError("Converted TRACKB cannot fit the start scene reader")
    return banks._literals(data)


def _adapters(source):
    edition = source.edition
    ps = edition == "PlayStation 2 USA SLUS_208.11"
    xbox = edition.startswith("Original Xbox ")
    gc = edition.startswith("GameCube ")
    if ps:
        from psdata import convert_textures as texture
        from pmesh import convert as mesh
    elif xbox:
        from xtex import convert as texture
        from xmesh import convert as mesh
    elif gc:
        from gtex import convert as texture
        from gmesh import convert as mesh
    else:
        raise ValueError("Unsupported edition")
    pack = texture if ps else _single(texture)
    return ps, xbox, gc, texture, mesh, pack


SHARED = ("Cars/TEXTURES.BIN", "FrontEnd/MAGAZINE_TEXTURES.BIN",
          "FrontEnd/Road_Segment.bin", "FrontEnd/TSELECT.BIN",
          "Global/DYNTEX.BIN", "Global/HUDTEX.BIN")


def common_banks(source, emit, pc_tuning, shared):
    """Keep probe and batch gameplay data byte-identical."""
    ps, _, gc, texture, _, pack = _adapters(source)
    if gc:
        import gscene
    for name in ("Languages/English.bin", "Languages/LanguageTextures.bin",
                 "Global/GLOBALA.BUN", "Global/GLOBALB.BUN", "Global/INGAMEB.BUN",
                 "FrontEnd/FrontB.lzc"):
        if ps and not name.startswith("Languages/"):
            # PS2 gameplay banks also contain indexed textures and local
            # fonts. Preserve their slots while converting the art.
            import menu_banks
            data = menu_banks.convert(source, name)
        else:
            data = banks.convert(source, name, texture_converter=texture)
        if gc and name == "Global/INGAMEB.BUN":
            data = gscene.bank(data)
        if pc_tuning and name == "Global/GLOBALB.BUN":
            import tuning
            data = tuning.normalize(data)
        emit(name, data)
    if shared:
        for name in shared:
            emit(name, pack(source.read(name)))


def _plan(source, args, emit):
    ps, xbox, gc, texture, mesh, pack = _adapters(source)
    if gc:
        import gscene
    if args.section is not None and not ps:
        raise ValueError("--section applies to PS2 only. Use --world for Xbox or GameCube.")
    names = Path(__file__).with_name("assets.txt").read_text("ascii").splitlines()
    car = "Cars/" + args.car.upper() + "/"
    track = f"Tracks/TRACKB{args.track}.lzc"
    carfiles = {name.lower(): name for name in names if name.startswith(car)}
    if (car+"GEOMETRY.BIN").lower() not in carfiles or track not in names:
        raise ValueError("Select a car and track listed in builder/assets.txt")
    common_banks(source, emit, args.pc_tuning, SHARED if args.shared else ())
    for leaf in ("TEXTURES.BIN", "VINYLS.BIN", "GEOMETRY.BIN"):
        name = carfiles.get((car+leaf).lower())
        if not name:
            continue
        if not source.size(name):
            raise ValueError("Empty source " + name)
        emit(name, (mesh if leaf == "GEOMETRY.BIN" else pack)(source.read(name)))
    if args.world:
        if ps:
            import pskin
            import pworld
            result = pworld.convert(source, args.track, mesh=pskin.convert_root,
                                    texture=pskin.convert_texture)
        else:
            import world
            if xbox:
                from xmesh import convert_root
            else:
                from gworld import convert_root
            result = world.convert(source, args.track, mesh=convert_root, texture=texture)
        for name, data in result.items():
            if name == track:
                data = _track_table(data)
            elif gc:
                data = gscene.stream(data)
            emit(name, data)
    else:
        # Keep the matching table for route probes only. Raw section offsets
        # point into the original data, never into an invented game stream.
        emit(track, source.read(track))
    tex = f"Tracks/TEX{args.track}TRACK.BIN"
    if tex in names and source.size(tex):
        emit(tex, pack(source.read(tex)))
    if args.section is not None:
        import pworld
        import pskin
        data, _ = pworld.Track(source, args.track).section(
            args.section, mesh=pskin.convert_root, texture=pskin.convert_texture)
        emit("Sections/sample.bin", data)
    if args.movie:
        import console_movies
        movie = "Movies/01_DAY." + ("mpc" if ps else "mad")
        emit("Movies/01_DAY.mad", None,
             lambda path: console_movies.convert(source, movie, path))


def run(args):
    if args.section is not None and not args.section.strip():
        raise ValueError("Expected a nonempty PS2 section name")
    source = console_source.open_source(args.source)
    if source is None:
        raise ValueError("Expected an Underground console input")
    out = args.out.absolute()
    if out.exists() or out.is_symlink() or out.resolve().is_relative_to(args.source.resolve()):
        raise ValueError("Choose a new destination outside the input")
    out.parent.mkdir(parents=True, exist_ok=True)
    report = {"source": source.edition, "playable": False, "files": {},
              "limits": ["Host probes only. No playable game or executable.",
                         "Mixed banks can still contain platform geometry and textures.",
                         "Retail PC identity, tuning, audio and full frontend not validated."]}
    with tempfile.TemporaryDirectory(prefix="ug-trial-", dir=out.parent) as tmp:
        stage = Path(tmp) / "sample"
        stage.mkdir()

        def emit(name, data, write=None):
            path = stage/name
            if (not name.isascii() or Path(name).drive or ":" in name or "\\" in name
                    or Path(name).is_absolute() or ".." in Path(name).parts
                    or not path.resolve().is_relative_to(stage.resolve())):
                raise ValueError("Invalid output name")
            path.parent.mkdir(parents=True, exist_ok=True)
            if write:
                report["movie_frames_samples_rate_ticks"] = write(path)
            else:
                with path.open("xb") as f:
                    f.write(data)
            report["files"][name] = path.stat().st_size
            print("Probe file:", name, path.stat().st_size, flush=True)

        _plan(source, args, emit)
        report["pc_tuning"] = args.pc_tuning
        report["ps2_section"] = args.section
        if args.effects:
            import vehicle_audio
            for name in vehicle_audio.convert(source, stage):
                report["files"][str(name)] = (stage/name).stat().st_size
        (stage/"PROBE_ONLY.json").write_text(json.dumps(report, indent=2)+"\n", encoding="ascii")
        if out.exists() or out.is_symlink():
            raise ValueError("Destination already exists")
        stage.rename(out)
    print("Probe data only. Not playable.", source.edition)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--car", default="240SX")
    parser.add_argument("--track", type=int, default=1003)
    parser.add_argument("--shared", action="store_true", help="Include shared HUD, car and menu textures")
    parser.add_argument("--movie", action="store_true", help="Transcode the supplied 01_DAY prologue")
    parser.add_argument("--pc-tuning", action="store_true",
                        help="Use 1.4 USA drive-split item values for the host tuning probe")
    parser.add_argument("--effects", action="store_true", help="Import supported vehicle audio banks")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--section", help="Adapt one PS2 sector, e.g. Z17 on 1001")
    group.add_argument("--world", action="store_true", help="Adapt PS2, Xbox or GameCube track streams")
    try:
        run(parser.parse_args())
    except (OSError, ValueError, ImportError, KeyError) as exc:
        parser.exit(1, "Cannot export trial: " + str(exc) + "\n")
