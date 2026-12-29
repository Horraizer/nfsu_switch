"""Convert console-origin data. The standalone command produces only host test data."""
import argparse
from contextlib import contextmanager
import json
from pathlib import Path
import shutil
import sys
import tempfile

import banks
import console_source
import console_trial

_PS2 = "PlayStation 2 USA SLUS_208.11"
_GC = "GameCube USA GNDE69"
_XB = "Original Xbox 45410047"
_GC_MISSING = ("Movies/04_GUM_e.mad", "Movies/NASCAR.mad", "Movies/THX_logo.mad")
_EMPTY_BANKS = ("FrontEnd/FRONTA.BUN", "Global/CHARACTERSA.BIN", "Global/INGAMEA.BUN")
_COMMON = ("Global/GLOBALA.BUN", "Global/GLOBALB.BUN", "Global/INGAMEB.BUN",
           "FrontEnd/FrontB.lzc", "Languages/English.bin", "Languages/LanguageTextures.bin",
           "Languages/LANGUAGE_ENGLISH.bin", "Global/InGameB.lzc") + _EMPTY_BANKS
_SHARED = tuple(n for n in console_trial.SHARED if not n.startswith("Cars/"))
_TUNNEL = "FrontEnd/Tunnel.bin"
_STREAMS = {
    "SNDSTREAMS/STRM_Music_UG0_MB.ast",
    "SNDSTREAMS/STRM_SpecialStream_MB.ast",
    "SpeechStreams/STRM_English_Speech_MB.ast",
    "Sound/STRMBANK/STRM_Music_UG0_MB.abk",
    "Sound/STRMBANK/STRM_SpecialStream_MB.abk",
    "Sound/STRMBANK/STRM_English_Speech_MB.abk",
}


def _check(value, message):
    if not value:
        raise ValueError(message)


def _external_output(src, out):
    """Reject live sources, existing outputs and missing non-ASCII components."""
    _check(src.exists(), "Source not found.")
    console_source._stat(src)
    _check(not out.exists() and not out.is_symlink() and not out.is_junction(),
           "Choose a new output directory.")
    _check(".." not in out.parts and not out.resolve().is_relative_to(src.resolve()),
           "Output must be outside the original.")
    for path in (out, *out.parents):
        if path.exists():
            _check(path.is_dir(), "Output parent is not a directory.")
            break
        _check(path.name.isascii() and not path.is_symlink() and not path.is_junction(),
               "Use new ASCII directory names.")


def _disc(archive, target):
    size = console_source._archive_size(archive)
    _check(size, "Select a single-ISO 7z archive.")
    _check(shutil.disk_usage(target.parent).free > size, "Not enough space for a temporary ISO.")
    print("Reading the disc once from 7z. Temporary ISO bytes:", size, flush=True)
    with console_source._seven(archive, "x", "-so", "-bd") as proc, target.open("xb") as output:
        remaining = size
        while remaining:
            block = proc.stdout.read(min(remaining, 1024 * 1024))
            _check(block, "Incomplete console image in 7z.")
            output.write(block)
            remaining -= len(block)
        _check(not proc.stdout.read(1) and proc.wait() == 0, "Invalid or oversized 7z stream.")


@contextmanager
def _source(path, work):
    if path.is_file():
        with path.open("rb") as handle:
            archive = handle.read(6) == b"7z\xbc\xaf\x27\x1c"
        if archive:
            temporary = work / "disc.iso"
            _disc(path, temporary)
            path = temporary
    source = console_source.open_source(path)
    _check(source is not None and source.edition in (_PS2, _GC, _XB),
           "Expected the supported Underground PS2, GameCube or Xbox edition.")
    yield source


def _movies(edition, manifest):
    _check(edition in (_PS2, _GC, _XB), "Unsupported movie source.")
    plan = {}
    for name in manifest:
        if not name.startswith("Movies/"):
            continue
        if edition == _GC and name in _GC_MISSING:
            continue
        if edition == _PS2:
            # The US PS2 edition labels the ending of 04 as mpc, not GUM.
            plan[name] = ("Movies/04_mpc_e.mpc" if name == "Movies/04_GUM_e.mad"
                          else name[:-4] + ".mpc")
        else:
            plan[name] = name
    return plan


def _manifest():
    names = Path(__file__).with_name("assets.txt").read_text("ascii").splitlines()
    _check(len(names) == len(set(n.lower() for n in names)), "Duplicate manifest path.")
    for n in names:
        _check(n and not n.startswith("/") and not set(n).difference(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_.-")
            and not {"", ".", ".."}.intersection(n.split("/")), "Invalid manifest path.")
    return tuple(names)


def _expected(names, catalog, movies):
    expected = set(_COMMON + _SHARED)
    if not catalog:
        import menu_audio
        import vehicle_audio
        expected.update(n for n in names if n.startswith(("Cars/", "Tracks/")))
        expected.update(vehicle_audio.bank_names())
        expected.update(menu_audio.bank_names())
        expected.update(movies)
    _check(expected.issubset(names), "Manifest does not cover requested data.")
    return expected


def _convert(source, stage, catalog, skip_movies, *, gameplay=False):
    names = _manifest()
    plan = {} if catalog or skip_movies else _movies(source.edition, names)
    expected = _expected(names, catalog, plan)
    if gameplay:
        try:
            import frontend_tunnel
            import stream_audio
        except ModuleNotFoundError as exc:
            if exc.name in ("frontend_tunnel", "stream_audio"):
                raise ValueError(f"This kit is missing builder/{exc.name}.py.") from exc
            raise
        outputs = tuple(stream_audio.bank_names())
        _check(not catalog and not skip_movies and len(outputs) == len(_STREAMS)
               and set(outputs) == _STREAMS and _STREAMS.issubset(names)
               and expected.isdisjoint(_STREAMS), "Unexpected stream bank plan.")
        expected.update(_STREAMS)
        # Derived from FrontB for console gameplay only. Never a PC input.
        expected.add(_TUNNEL)
    lengths = {}
    converted = {}
    if plan or source.edition == _XB:
        try:
            import numpy
        except ImportError as exc:
            raise ValueError("NumPy required for Xbox textures and movies. Use Python packages.") from exc
    if plan:
        import console_movies
        if source.edition != _XB:
            import scipy.signal
        for movie in plan.values():
            _check(8 <= source.size(movie) <= 128 << 20, "Missing or unsupported movie " + movie)
        if source.edition == _PS2:
            _check(shutil.which("ffmpeg"), "Install FFmpeg to convert PS2 movies.")
    if not catalog:
        import car_set
        import course_set
        import menu_audio
        import vehicle_audio

    def record(name):
        _check(name in expected and name not in lengths, "Unexpected file " + str(name))
        size = (stage / name).stat().st_size
        if not size:
            _check((name in _EMPTY_BANKS or name.startswith("Tracks/STREAM"))
                   and source.size(name) == 0, "Unexpected empty file " + name)
        lengths[name] = size
        print(f"[{len(lengths)}/{len(expected)}] {name} {size}", flush=True)

    def emit(name, data):
        _check(name in expected and name not in lengths, "Unexpected file " + str(name))
        path = stage / name
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as handle:
            handle.write(data)
        record(name)

    console_trial.common_banks(source, emit, True, _SHARED)
    if gameplay:
        emit(_TUNNEL, frontend_tunnel.convert((stage / "FrontEnd/FrontB.lzc").read_bytes()))
    for name in _EMPTY_BANKS:
        _check(source.size(name) == 0, "Unexpected data in " + name)
        emit(name, source.read(name))
    english = "Languages/LANGUAGE_ENGLISH.bin"
    emit(english, banks.convert(source, english))
    # InGameB.lzc is the compressed view of INGAMEB.BUN. Only emit the
    # converted pair when the supplied originals really describe one bank.
    import world
    compressed = "Global/InGameB.lzc"
    mixed = "Global/INGAMEB.BUN"
    _check(world._image(source.read(compressed)) == source.read(mixed),
           "INGAMEB and its compressed copy disagree.")
    emit(compressed, banks._literals((stage / mixed).read_bytes()))
    if not catalog:
        car_set.convert(source, emit)
        course_set.convert(source, emit)
        for name in vehicle_audio.convert(source, stage):
            record(Path(name).as_posix())
        menu_audio.convert(source, emit)
        if gameplay:
            stream_audio.convert(source, emit)
        for name, key in plan.items():
            path = stage / name
            path.parent.mkdir(exist_ok=True)
            frames, samples, rate, ticks = console_movies.convert(source, key, path)
            record(name)
            converted[name] = dict(member=key, frames=frames, samples=samples,
                                   sample_rate=rate, video_ticks=ticks)
    _check(lengths.keys() == expected, "Missing files: " + ", ".join(sorted(expected-lengths.keys())))
    actual = {p.relative_to(stage).as_posix() for p in stage.rglob("*") if p.is_file()}
    _check(actual == expected, "Staged file set changed.")
    if gameplay:
        return tuple(lengths)
    return dict(source=source.edition, playable=False, catalog_only=catalog, pc_tuning=True,
                movies=converted, files=lengths, omitted=sorted(set(names)-expected),
                limits=["Private host diagnostics only. Do not install.",
                        "The remaining UI, audio, scene and device paths require runtime work."])


def convert_game(src, stage, work, edition):
    """Fill a new private builder stage from one source. No probe files."""
    _external_output(src, stage)
    _check(stage.resolve().is_relative_to(work.resolve()) and
           not work.resolve().is_relative_to(src.resolve()), "Invalid private staging directory.")
    stage.mkdir(parents=True)
    with _source(src, work) as source:
        _check(source.edition == edition, "Underground edition changed since inspection.")
        return _convert(source, stage, False, False, gameplay=True)


def prepare(src, destination, *, catalog=False, skip_movies=False):
    src = Path(src).absolute()
    out = Path(destination).absolute()
    _external_output(src, out)
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="ug-prepare-", dir=out.parent) as folder:
        work = Path(folder)
        stage = work / "result"
        stage.mkdir()
        with _source(src, work) as source:
            print("Preparing host data only.", source.edition, flush=True)
            report = _convert(source, stage, catalog, skip_movies)
        (stage / "PROBE_ONLY.json").write_text(json.dumps(report, indent=2)+"\n", encoding="ascii")
        _external_output(src, out)
        stage.rename(out)
    print("Host data ready. No playable build:", out)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--catalog-only", action="store_true", help="Only prepare common banks and menu packs")
    group.add_argument("--skip-movies", action="store_true", help="Omit movies and their conversion dependencies")
    args = parser.parse_args()
    try:
        prepare(args.source, args.out, catalog=args.catalog_only, skip_movies=args.skip_movies)
    except (ImportError, KeyError, OSError, ValueError, RuntimeError) as exc:
        parser.exit(1, "Cannot prepare console data. " + ascii(str(exc)) + "\n")


if __name__ == "__main__":
    main()
