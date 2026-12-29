"""Import supplied EA console cinematics for the existing MovieReader.

Offline only. The input is one local file. No PC assets or network access.
Xbox and GameCube MAD video is copied verbatim. PS2 MPEG-2 is transcoded.
"""
from array import array
from functools import lru_cache
import math
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile


def _check(ok, why):
    if not ok:
        raise ValueError("Movie: " + why)


def _parts(data):
    pos = 0
    while pos < len(data):
        _check(pos + 8 <= len(data), "truncated chunk")
        tag, n = struct.unpack_from("<4sI", data, pos)
        _check(8 <= n <= 1048576 and n <= len(data) - pos, "bad chunk size")
        yield tag, memoryview(data)[pos:pos+n]
        pos += n


def _format(b):
    _check(bytes(b[8:10]) == b"PT" and len(b) >= 13, "missing audio platform")
    platform = int.from_bytes(b[10:12], "little")
    attrs = {}
    p = 12
    while p < len(b):
        t = b[p]
        p += 1
        if t in (254, 255):
            break
        if t in (252, 253):
            continue
        _check(p < len(b), "short audio tag")
        n = b[p]
        p += 1
        _check(n <= 4 and n <= len(b) - p and t not in attrs, "unsupported audio tag")
        attrs[t] = int.from_bytes(b[p:p+n], "big")
        p += n
    else:
        raise ValueError("Movie: unterminated audio header")
    fmt = (platform, attrs.get(160), attrs.get(130))
    _check(attrs.get(128) == 3 and fmt in (
        (5, 10, 2), (6, 10, 2), (7, None, 2), (7, None, 6)), "unsupported audio codec")
    rate = attrs.get(132)
    total = attrs.get(133, 0)
    _check(rate in ((32028, 48000) if platform == 6 else (44100, 48000))
           and 0 < total <= 12000000, "unsupported audio format")
    return platform, attrs[130], rate, total


def _chunk(tag, body=b""):
    return tag + struct.pack("<I", len(body)+8) + body


def _header(rate, samples):
    return _chunk(b"SCHl", b"PT\0\0\xfd\x80\x01\x02\x82\x01\x02\x84\x02" +
                  struct.pack(">H", rate) + b"\x85\x04" + struct.pack(">I", samples) +
                  b"\xa0\x01\x0a\xff\0\0\0")


def _unpack_audio(chunks, fmt):
    import numpy as np
    platform, channels, rate, total = fmt
    endian = ">" if platform == 6 else "<"
    header = struct.Struct(endian + "I" * (1+channels))
    base = header.size + 8
    done = 0
    pcm = np.empty((2, total), np.int16)
    history = [(0, 0), (0, 0)]
    for b in chunks:
        _check(len(b) >= base, "truncated audio chunk")
        frames, *offs = header.unpack_from(b, 8)
        _check(0 < frames <= min(total-done, 65536), "invalid audio duration")
        offs.append(len(b)-base)
        _check(offs[0] == 0 and all(a < z for a, z in zip(offs, offs[1:])),
               "invalid channel offsets")
        lanes = [b[base+a:base+z] for a, z in zip(offs, offs[1:])]
        out = pcm[:, done:done+frames]
        if platform == 7:
            _check(all(len(x) >= 2*frames for x in lanes), "truncated PCM")
            samples = [np.frombuffer(x, "<i2", frames) for x in lanes]
            if channels == 2:
                out[:] = samples
            else:
                # EA order L, C, R, Ls, Rs, LFE. Fold center and surround at
                # -3 dB relative to the fronts, with fixed headroom. Omit LFE.
                for ch in range(2):
                    mix = samples[ch*2].astype(np.float32) + (
                        samples[1].astype(np.float32) + samples[3+ch]) * 0.70710678
                    out[ch] = np.rint(mix / 2.41421356).clip(-32768, 32767)
        else:
            for ch, lane in enumerate(lanes):
                out[ch], history[ch] = _xa(lane, frames, history[ch])
        done += frames
    _check(total == done, "incomplete audio")
    if rate == 32028:
        from scipy.signal import resample_poly
        g = math.gcd(48000, rate)
        pcm = np.rint(resample_poly(pcm.astype(np.float32), 48000//g, rate//g,
                                    axis=1)).clip(-32768, 32767).astype(np.int16)
        rate = 48000
    return pcm, rate


def _xa(lane, frames, history):
    h1, h2 = history
    out = array("h")
    pos = 0
    while len(out) < frames:
        _check(pos < len(lane), "truncated XA2")
        ctrl = lane[pos]
        take = min(28, frames-len(out))
        if ctrl == 238:
            _check(len(lane)-pos >= 61, "short PCM reset")
            h1, h2, *raw = struct.unpack_from(">30h", lane, pos+1)
            out.extend(raw[:take])
            pos += 61
        else:
            _check(ctrl < 64 and len(lane)-pos >= 15, "bad XA2 block")
            c1 = (0, 240, 460, 392)[ctrl >> 4]
            c2 = (0, 0, -208, -220)[ctrl >> 4]
            scale = 1 << (20-(ctrl & 15))
            for i in range(take):
                packed = lane[pos+1+i//2]
                val = packed & 15 if i & 1 else packed >> 4
                v = (scale * (val if val < 8 else val-16) + c1*h1 + c2*h2) >> 8
                h2, h1 = h1, -32768 if v < -32768 else 32767 if v > 32767 else v
                out.append(h1)
            pos += 15
    return out, (h1, h2)


def _pcm_chunk(pcm):
    import numpy as np
    n = pcm.shape[1]
    blocks = (n+27)//28
    buf = np.zeros((2, blocks, 61), np.uint8)
    buf[:, :, 0] = 238
    padded = np.zeros((2, blocks*28), ">i2")
    padded[:, :n] = pcm
    buf[:, :, 5:] = padded.view(np.uint8).reshape(2, blocks, 56)
    return _chunk(b"SCDl", struct.pack("<III", n, 0, blocks*61)+buf.tobytes())


def _convert(data, output):
    _check(8 <= len(data) <= 128*1024**2, "invalid source length")
    tags = (b"MADk", b"MADe", b"MADm", b"MPCh")
    video, audio = [], []
    fmt = count = None
    ended = False
    for tag, b in _parts(data):
        if tag in tags:
            video.append(b)
        elif tag == b"SCHl" and fmt is None:
            fmt = _format(b)
        elif tag == b"SCCl" and count is None and fmt and len(b) == 12:
            count = int.from_bytes(b[8:], "big" if fmt[0] == 6 else "little")
        elif tag == b"SCDl" and fmt and not ended:
            audio.append(b)
        elif tag == b"SCEl" and not ended:
            ended = True
        else:
            raise ValueError("Movie: unexpected chunk " + repr(tag))
    _check(fmt and ended and count == len(audio) > 0, "missing audio or bad chunk count")
    ps2 = fmt[0] == 5
    _check(0 < len(video) <= 8000 and data[:4] == (b"MPCh" if ps2 else b"MADk")
           and all((v[:4] == b"MPCh") == ps2 for v in video), "invalid video stream")
    pcm, rate = _unpack_audio(audio, fmt)
    samples = pcm.shape[1]
    n = len(video)
    _check(n <= samples <= 65536*n, "audio packet size")
    duration = 0
    frames = _mpeg(video) if ps2 else iter(video)
    for i, frame in enumerate(frames):
        _check(i < n and 26 <= len(frame) <= 1048576, "bad video frame")
        ticks, w, h = struct.unpack_from("<IHH", frame, 12)
        _check(65535 <= ticks <= 65535000 and 16 <= w <= 1024 and 16 <= h <= 1024
               and not (w % 16 or h % 16), "bad MAD metadata")
        duration += ticks
        output.write(frame)
        if i == 0:
            output.write(_header(rate, samples))
            output.write(_chunk(b"SCCl", struct.pack("<I", n)))
        output.write(_pcm_chunk(pcm[:, i*samples//n:(i+1)*samples//n]))
    output.write(_chunk(b"SCEl"))
    return n, samples, rate, duration


def convert(source, name, destination):
    """Write a new MAD movie, never replace an existing file."""
    dest = Path(destination)
    size = source.size(name)
    _check(8 <= size <= 128*1024**2, "invalid source length")
    step = 32*1024**2
    data = b"".join(source.read(name, i, min(step, size-i)) for i in range(0, size, step))
    _check(len(data) == size, "short source")
    with dest.open("xb") as f:
        try:
            return _convert(data, f)
        except BaseException:
            f.close()
            dest.unlink()
            raise


@lru_cache(maxsize=1)
def _tables():
    import numpy as np
    root = Path(__file__).resolve().parents[1]
    header = root / "src/intro_movie_tables.h"
    if not header.is_file():
        header = root / "host/src/intro_movie_tables.h"
    text = header.read_text("ascii")

    def get(name):
        raw = text.split(" "+name+"[", 1)[1].split("=", 1)[1].split(";", 1)[0]
        return np.array([int(x, 0) for x in re.findall(r"0x[0-9a-f]+|[0-9]+", raw)])

    # Encode in the decoder's natural MPEG-1 coefficient order. Regular VLCs
    # include a sign bit. Escape uses a signed 10-bit level and six-bit run.
    vlc = get("vlc").reshape(113, 2)
    codes = np.zeros((64, 512), np.int32)
    lens = np.zeros_like(codes)
    for (v, n), run, level in zip(vlc, get("runs"), get("levels")):
        codes[run, level], lens[run, level] = 2*v, n+1
    order = sorted(range(64), key=lambda i: (i//8+i%8,
                   (i//8 if (i//8+i%8) & 1 else -(i//8))))
    return get("intra").astype(np.float32), codes, lens, order


def _packbits(value, length):
    import numpy as np
    end = np.cumsum(length, dtype=np.int64)
    start = end-length
    pos = start >> 5
    # Bitstream is most significant bit first with bytes swapped per 16 bits.
    words = np.zeros((int(end[-1])+31)//32 + 1, np.uint32)
    v = value.astype(np.uint64) << (64-length-(start & 31)).astype(np.uint64)
    np.bitwise_or.at(words, pos, (v >> 32).astype(np.uint32))
    np.bitwise_or.at(words, pos+1, v.astype(np.uint32))
    return words[:-1].astype(">u4").view(np.uint16).byteswap().tobytes()


def _keyframe(yuv, w, h, quant=3):
    import numpy as np
    from scipy.fft import dctn
    intra, codes, lens, order = _tables()
    plane = np.frombuffer(yuv, np.uint8)
    l = w*h
    y = plane[:l].reshape(h//16, 2, 8, w//16, 2, 8)
    y = y.transpose(0, 3, 1, 4, 2, 5).reshape(-1, 4, 8, 8)
    uv = plane[l:].reshape(2, h//16, 8, w//16, 8)
    uv = uv.transpose(1, 3, 0, 2, 4).reshape(-1, 2, 8, 8)
    samples = np.concatenate((y, uv), axis=1).reshape(-1, 8, 8).astype(np.float32)
    freq = dctn(samples, axes=(1, 2), norm="ortho").reshape(-1, 64)
    # AAN factors cancel the decoder's inverse transform scaling.
    ac = np.rint(freq*(8.0/(quant*intra))).clip(-511, 511).astype(np.int32)
    ac[:, 0] = 1
    block, pos = np.nonzero(ac[:, order])
    dc = pos == 0
    levels = ac[block, np.asarray(order)[pos]]
    run = np.where(dc, 0, pos-np.roll(pos, 1)-1)
    magn = np.abs(levels)
    sizes = lens[run, magn]
    vals = codes[run, magn] | (levels < 0)
    esc = sizes == 0
    vals[esc] = (1 << 16) | ((levels[esc] & 1023) << 6) | run[esc]
    sizes[esc] = 22
    # The preceding block's EOB precedes each DC except the first.
    vals[dc] = 512 | ((np.rint(freq[:, 0]/8).astype(np.int32)-128) & 255)
    sizes[dc] = 10
    vals[0] &= 255
    sizes[0] = 8
    payload = _packbits(np.append(vals, 2), np.append(sizes, 2))
    # 30000/1001 Hz. Native ticks match the retail MAD streams.
    return _chunk(b"MADk", struct.pack("<IIHHBBH", 0, 2186720, w, h, 2, quant, 1) + payload)


def _mpeg(video):
    seq = video[0]
    _check(len(seq) >= 16 and seq[8:12] == b"\0\0\1\xb3", "bad MPEG sequence")
    fmt = int.from_bytes(seq[12:16], "big")
    w, h = fmt >> 20, (fmt >> 8) & 4095
    _check((w, h) in ((512, 256), (320, 240)) and fmt & 15 == 4,
           "unsupported MPEG dimensions or frame rate")
    size = w*h*3//2
    # Cap decoder output and require exactly one decoded picture per packet.
    # Only local elementary video bytes are passed. No audio device is opened.
    with tempfile.TemporaryFile() as mpeg:
        for b in video:
            mpeg.write(b[8:])
        mpeg.seek(0)
        exe = shutil.which("ffmpeg")
        _check(exe, "FFmpeg is required for PS2 video. Add ffmpeg to PATH.")
        args = [exe, "-nostdin", "-hide_banner", "-v", "error", "-xerror",
                "-protocol_whitelist", "pipe", "-threads", "2", "-f", "mpegvideo",
                "-i", "pipe:0", "-an", "-pix_fmt", "yuv420p", "-vsync", "0",
                "-frames:v", str(len(video)+1), "-f", "rawvideo", "pipe:1"]
        with subprocess.Popen(args, stdin=mpeg, stdout=subprocess.PIPE,
                              creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)) as proc:
            try:
                for _ in video:
                    data = proc.stdout.read(size)
                    _check(len(data) == size, "missing MPEG frame")
                    yield _keyframe(data, w, h)
                _check(not proc.stdout.read(1) and proc.wait() == 0, "MPEG frame count or decode error")
            finally:
                if proc.poll() is None:
                    proc.kill()
