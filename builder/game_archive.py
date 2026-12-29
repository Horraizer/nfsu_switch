"""Stream selected installed-game data to fixed, manifest-supplied names."""
from pathlib import Path
import shutil
import stat
import subprocess
import zipfile
import zlib


def select_members(names, required, game):
    paths = {}
    for item in names:
        path = item.replace("\\", "/")
        if ":" in path or set(path.split("/")) & {"", ".", ".."}:
            continue
        paths.setdefault(path.casefold(), []).append(item)
    anchor = required[0].casefold()
    roots = [name[:-len(anchor)] for name in paths
             if name == anchor or name.endswith("/" + anchor)]
    roots = [root for root in roots if all(root + p.casefold() in paths for p in required)]
    if not roots:
        if "system.cnf" in paths or "nfs/zdir.bin" in paths:
            raise ValueError(f"This is a PlayStation 2 disc. Select installed {game} PC files.")
        raise ValueError(f"Missing {game} PC data. Choose one complete installed PC game tree. "
                         "Installer discs and archives of other images are not supported.")
    if len(roots) != 1 or any(len(paths[roots[0] + p.casefold()]) != 1 for p in required):
        raise ValueError(f"Multiple copies of {game} data. Select just one installed game.")
    return {p: paths[roots[0] + p.casefold()][0] for p in required}


def copy_member(stream, dest, size, crc=None):
    dest.parent.mkdir(exist_ok=True, parents=True)
    actual = 0
    with dest.open("xb") as out:
        while size:
            chunk = stream.read(min(size, 1024 * 1024))
            if not chunk:
                raise ValueError("Truncated archive member: " + dest.name)
            out.write(chunk)
            actual = zlib.crc32(chunk, actual)
            size -= len(chunk)
    if crc is not None and crc != actual:
        raise ValueError("Archive CRC mismatch: " + dest.name)


def seven_zip(source, root, required, game, size_limit, min_size):
    program = shutil.which("7z") or shutil.which("7zz") or "C:/Program Files/7-Zip/7z.exe"
    if not Path(program).is_file():
        raise ValueError("7-Zip is required for ISO or 7z. A PC folder or ZIP also works.")
    raw = subprocess.check_output([program, "l", "-ba", "-slt", "-sccUTF-8", "--", source],
                                  stdin=subprocess.DEVNULL)
    listing = raw.decode("utf-8-sig").replace("\r\n", "\n")
    entries = [dict(line.split(" = ", 1) for line in block.splitlines() if " = " in line)
               for block in listing.split("\n\n")]
    selected = select_members((e["Path"] for e in entries if "Path" in e), required, game)
    targets = {item: name for name, item in selected.items()}
    members = []
    for entry in entries:
        item = entry.get("Path")
        if item not in targets:
            continue
        name = targets[item]
        if (not item.isascii() or not item.isprintable() or item.startswith(("@", "-"))
                or "*" in item or "?" in item):
            raise ValueError("Use a folder or ZIP for this archive prefix.")
        if (entry.get("Folder") == "+" or entry.get("Encrypted") == "+"
                or entry.get("Symbolic Link") or entry.get("Hard Link")
                or entry.get("Attributes", "").startswith("D") or " lrw" in entry.get("Attributes", "")
                or not entry.get("Size", "").isdigit()):
            raise ValueError("Expected an unencrypted regular file: " + name)
        size = int(entry["Size"])
        if not min_size <= size <= size_limit:
            raise ValueError("Invalid file size: " + name)
        crc = int(entry["CRC"], 16) if entry.get("CRC") else (0 if not size else None)
        members.append((item, name, size, crc))
    check_total(size for _, _, size, _ in members)

    # A solid 7z can require decoding all earlier files for each requested
    # member. Batch within the Windows command length limit, verifying each
    # boundary by CRC. Read ISO entries without CRCs individually.
    batch = 1
    if all(crc is not None for _, _, _, crc in members):
        batch = max(1, 27000 // max(len(item) + 3 for item in targets))
    for i in range(0, len(members), batch):
        group = members[i:i + batch]
        command = [program, "x", "-so", "-spd", "-ssc", "--", source, *(m[0] for m in group)]
        with subprocess.Popen(command, stdout=subprocess.PIPE, stdin=subprocess.DEVNULL) as proc:
            try:
                for _, name, size, crc in group:
                    copy_member(proc.stdout, root / name, size, crc)
                if proc.stdout.read(1) or proc.wait() != 0:
                    raise ValueError("Cannot read " + game + " archive. Try a folder or ZIP.")
            finally:
                if proc.poll() is None:
                    proc.kill()


def check_total(sizes):
    if sum(sizes) > 2 * 1024**3:
        raise ValueError("The selected game files exceed the 2 GiB import limit.")


def stage(source, root, required, game, size_limit, min_size=0):
    # Archive paths only select input streams. Never extract to a member path.
    if source.suffix.lower() in (".iso", ".7z"):
        seven_zip(source, root, required, game, size_limit, min_size)
    elif source.suffix.lower() == ".zip":
        with zipfile.ZipFile(source) as archive:
            members = select_members(archive.namelist(), required, game)
            check_total(archive.getinfo(item).file_size for item in members.values())
            for name, item in members.items():
                info = archive.getinfo(item)
                if (not min_size <= info.file_size <= size_limit or info.flag_bits & 1
                        or "\0" in info.orig_filename or stat.S_ISLNK(info.external_attr >> 16)
                        or info.is_dir() or info.external_attr & 0x10):
                    raise ValueError("Invalid or encrypted archive member: " + name)
                with archive.open(info) as stream:
                    copy_member(stream, root / name, info.file_size, info.CRC)
    else:
        raise ValueError(f"Select a {game} PC folder, ZIP, 7z or ISO.")
