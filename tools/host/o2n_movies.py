#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Makes a movie pack (movies.pack, include/o2n/romfs.h): the large WebM movies
of a dump re-encoded ahead of time to at most 1280x720, which the console
decodes with about a quarter of the time and decoder memory a 2560x1440 movie
takes. The runtime serves the pack's bytes where the game reads the original.

A new movie occupies the old one's place exactly (file, offset, length): the
re-encoded WebM, then an EBML Void element that the new Segment size takes in
and that hides the old bytes behind it. So the RomFS and archive file tables
stay as they are. A movie inside a CRA archive (tools/shaders/o2n_cra.py) is
scrambled again, with one 16-byte block of the Void chosen so that the file's
checksum in the archive does not change.

Video becomes libvpx VP9, the codec the runtime decodes: fitted into --max
with its aspect ratio, at most --fps frames a second (else the original frame
times), capped in bitrate (--max-rate, by default 4 Mbit/s for 1280x720 at
30 fps, scaled by pixels and by frame rates above 30), with key frames where
the original has them. Audio is copied. --remote encodes over ssh on another
machine (--hwdec vaapi decodes on its GPU; the VP9 encode stays on the CPU).
Each result is verified before it is packed: read as the game will read it, it
must have the original's video and audio packet counts and its duration.

  o2n_movies.py [--nro NRO] [--max 1280x720] [--fps 30] [--max-rate 4]
                [--crf 30] [--remote HOST]
                [--hwdec vaapi] [--only PATH]... [--list] [--check PACK] ROMFS WORK

--check PACK prints one JSON line saying whether PACK has a range, at its place
in this dump, for every movie these options would re-encode. A pack made with a
lower bar or for another game update misses some; the size and frame rate its
movies were made with are not looked at.

Modules found in the modules folder beside ROMFS (sdftp.py pull-modules) count
as --nro. The pack is WORK/movies.pack or --pack; sdftp.py push-movies
<profile> uploads it (the profile's movie_pack).
"""
import argparse
import json
import os
import shlex
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, "..", "shaders"), HERE]
import o2n_cra  # noqa: E402
from o2n_guard import MIB, Guard, NoRoom, default_jobs, step_back  # noqa: E402
from o2n_shextract import saved_modules  # noqa: E402

# WebM (EBML) element IDs.
EBML = bytes.fromhex("1a45dfa3")
SEGMENT = bytes.fromhex("18538067")
VOID = 0xEC
VOID_HEADER = 9  # the ID and an 8-byte size

# movies.pack: magic, u32 count, u32 entry size; entries; data in 16s.
MAGIC = b"O2NROVL1"
HEADER = 0x10
ENTRY = 0x140
PATH_MAX = 0x100
NUMBERS = "<QQQQQ"  # file size, offset, length, place in the pack, check
CHECK = 4096        # bytes of the original that the check covers
MAX_RANGES = 1 << 16

# The console is unlikely to keep up with a larger decode.
MAX_SIZE = (1280, 720)
# Bitrate cap without --max-rate, and the video it is meant for.
AUTO_KBPS = 4000
AUTO_PIXELS = 1280 * 720
AUTO_FPS = 30

MASK64 = 2 ** 64 - 1
ENCODE_MEMORY = 700 * MIB  # what an encode is booked at


class Error(Exception):
    pass


def say(text):
    print("o2n_movies: %s" % text)


def complain(text):
    print("o2n_movies: %s" % text, file=sys.stderr)


def fnv64(data):
    """64-bit FNV-1a, as the runtime computes it."""
    value = 0xcbf29ce484222325
    for byte in data:
        value = (value ^ byte) * 0x100000001b3 & MASK64
    return value


def read_at(path, offset, count):
    with open(path, "rb") as f:
        f.seek(offset)
        return f.read(count)


def replace_with(path, data):
    """Writes data to path by way of a temporary file."""
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)


# --- WebM ----------------------------------------------------------------------

def vint(data, at):
    """The EBML variable-length size at `at`: (value, bytes it takes). The
    number of leading zero bits of the first byte gives the length."""
    if at >= len(data):
        raise Error("EBML cut short")
    first = data[at]
    length = 9 - first.bit_length()
    if length > 8 or at + length > len(data):
        raise Error("bad EBML size at 0x%x" % at)
    whole = int.from_bytes(bytes(data[at:at + length]), "big")
    return whole & ((1 << 7 * length) - 1), length


def segment(data):
    """The Segment of a WebM file: (offset of its size field, that field's
    length, offset of its contents, size, whether the size is "unknown")."""
    if data[:4] != EBML:
        raise Error("not an EBML file")
    size, length = vint(data, 4)
    at = 4 + length + size
    if data[at:at + 4] != SEGMENT:
        raise Error("no Segment after the EBML header")
    field = at + 4
    size, length = vint(data, field)
    unknown = size == 2 ** (7 * length) - 1  # all ones
    return field, length, field + length, size, unknown


def fill_to(new, total, block):
    """The first bytes of a `total` byte movie that begins with the WebM `new`:
    `new` with its Segment size reaching to `total`, then the header of a Void
    element over everything after it, padded to a multiple of `block`. Only
    these bytes differ from the old movie; what follows is Void contents."""
    out = bytearray(new)
    field, length, contents, size, unknown = segment(out)
    if not unknown and contents + size != len(out):
        raise Error("bytes after the Segment")
    hidden = total - len(out) - VOID_HEADER
    if hidden < 2 * block:
        raise Error("the new movie (%d bytes) does not fit in the old one's %d"
                    % (len(out), total))
    out.append(VOID)
    out += (1 << 56 | hidden).to_bytes(8, "big")
    if not unknown:
        if length != 8:
            raise Error("the Segment's size field is %d bytes, not 8" % length)
        out[field:field + 8] = (1 << 56 | (total - contents)).to_bytes(8, "big")
    out += bytes(-len(out) % block)
    return bytes(out)


# --- CRA -----------------------------------------------------------------------

def block_sum(plain, word):
    """Sum modulo 2^64 of 64-bit word `word` (0 or 1) of every whole 16-byte
    block: what the archive's checksum (o2n_cra.unscramble) is made of."""
    blocks = struct.iter_unpack("<QQ", plain[:len(plain) & ~15])
    return sum(pair[word] for pair in blocks) & MASK64


def cra_range(path, new, old_plain):
    """(stored, plain) bytes that replace the start of the archive member
    `path`, whose plain bytes are old_plain, by the WebM `new`."""
    plain = bytearray(fill_to(new, len(old_plain), 16))
    plain += bytes(16)  # the block that balances the checksum
    if len(plain) > len(old_plain) & ~15:
        raise Error("the new movie does not fit in whole blocks of the old one")
    word = o2n_cra.sum_word(path)
    target = block_sum(old_plain[:len(plain)], word)
    balance = (target - block_sum(plain, word)) & MASK64
    struct.pack_into("<Q", plain, len(plain) - 16 + 8 * word, balance)
    plain = bytes(plain)
    stored = o2n_cra.scramble(path, plain)
    back = o2n_cra.unscramble(path, stored)[0]
    if back != plain or block_sum(plain, word) != target:
        raise Error("%s: the scrambled range does not read back" % path)
    return stored, plain


# --- The pack ------------------------------------------------------------------

def aligned(value):
    return value + (-value % 16)


def write_pack(out, ranges):
    """Writes dicts of path, file_size, offset, data (stored bytes) and check,
    in the order the runtime searches: by path, then offset."""
    ranges = sorted(ranges, key=lambda r: (r["path"], r["offset"]))
    for first, second in zip(ranges, ranges[1:]):
        same = first["path"] == second["path"]
        if same and second["offset"] < first["offset"] + len(first["data"]):
            raise Error("ranges overlap in %s" % first["path"])
    table = [struct.pack("<8sII", MAGIC, len(ranges), ENTRY)]
    places = []
    place = aligned(HEADER + ENTRY * len(ranges))
    for r in ranges:
        name = r["path"].encode()
        if not name or len(name) >= PATH_MAX or name[:1] == b"/":
            raise Error("bad path %r" % r["path"])
        numbers = struct.pack(NUMBERS, r["file_size"], r["offset"], len(r["data"]), place,
                              r["check"])
        table.append((name.ljust(PATH_MAX, b"\0") + numbers).ljust(ENTRY, b"\0"))
        places.append(place)
        place = aligned(place + len(r["data"]))
    with open(out + ".tmp", "wb") as f:
        f.write(b"".join(table))
        for at, r in zip(places, ranges):
            f.seek(at)
            f.write(r["data"])
    os.replace(out + ".tmp", out)


def read_pack(path):
    """The table of a pack: dicts of path, file_size, offset, length, check."""
    with open(path, "rb") as f:
        head = f.read(HEADER)
        if len(head) < HEADER or not head.startswith(MAGIC):
            raise Error("%s is not a movie pack" % path)
        count, entry_size = struct.unpack_from("<II", head, len(MAGIC))
        if entry_size != ENTRY or count > MAX_RANGES:
            raise Error("%s: an unknown pack layout" % path)
        table = f.read(ENTRY * count)
    if len(table) < ENTRY * count:
        raise Error("%s is cut short" % path)
    ranges = []
    for start in range(0, ENTRY * count, ENTRY):
        name = table[start:start + PATH_MAX].partition(b"\0")[0]
        size, offset, length, _place, check = struct.unpack_from(NUMBERS, table, start + PATH_MAX)
        ranges.append({"path": name.decode(errors="replace"), "file_size": size,
                       "offset": offset, "length": length, "check": check})
    return ranges


def check_pack(romfs, wanted_movies, pack):
    """Which of the wanted movies the pack lacks, and which it has a range for
    that was made from other bytes (file size or check differ)."""
    have = {(r["path"], r["offset"]): r for r in read_pack(pack)}
    report = {"wanted": len(wanted_movies), "ranges": len(have), "missing": [], "stale": []}
    for movie in wanted_movies:
        found = have.get((movie.romfs_file, movie.offset))
        if found is None:
            report["missing"].append(movie.path)
            continue
        original = read_at(os.path.join(romfs, movie.romfs_file), movie.offset,
                           min(found["length"], CHECK))
        if (found["file_size"], found["check"]) != (movie.file_size, fnv64(original)):
            report["stale"].append(movie.path)
    return report


# --- Finding the movies ----------------------------------------------------------

class Movie:
    """path names it (RomFS path, or archive#member); its `size` bytes lie at
    `offset` of the RomFS file romfs_file of file_size bytes. entry is its
    o2n_cra entry when it is in an archive."""

    def __init__(self, path, romfs_file, file_size, offset, size, entry=None):
        self.path = path
        self.romfs_file = romfs_file
        self.file_size = file_size
        self.offset = offset
        self.size = size
        self.entry = entry
        self.id = path.replace("/", "__").replace("#", "@")  # its work file name
        self.info = {}


def load_indexes(modules):
    """A game saves several modules; those holding an archive table count."""
    indexes = []
    for path in modules:
        try:
            with open(path, "rb") as f:
                indexes.append(o2n_cra.Index(f.read()))
        except o2n_cra.Error:
            pass
    return indexes


def archive_entries(indexes, size):
    """The first file table that fits into an archive of `size` bytes."""
    for index in indexes:
        try:
            entries = index.files()
        except o2n_cra.Error:
            continue
        if entries and all(e[3] + e[2] <= size for e in entries):
            return entries
    return None


def find_movies(romfs, nros):
    # Never answer "no movies" for a folder or archive that cannot be read:
    # the app would take it as "nothing needs re-encoding".
    if not os.path.isdir(romfs):
        raise Error("%s is not a folder: no RomFS to look in" % romfs)
    indexes = load_indexes(nros)
    movies = []
    for folder, subfolders, names in os.walk(romfs):
        subfolders.sort()
        for name in sorted(names):
            full = os.path.join(folder, name)
            relative = os.path.relpath(full, romfs).replace(os.sep, "/")
            size = os.path.getsize(full)
            with open(full, "rb") as f:
                magic = f.read(4)
                if magic == EBML:
                    movies.append(Movie(relative, relative, size, 0, size))
                if magic != o2n_cra.MAGIC:
                    continue
                entries = archive_entries(indexes, size)
                if entries is None:
                    raise Error("%s: a CRA archive and no module holds its file table: fetch "
                                "the game's modules (sdftp.py pull-modules)" % relative)
                movies.extend(Movie("%s#%s" % (relative, e[1]), relative, size, e[3], e[2], e)
                              for e in entries if o2n_cra.head(f, e)[:4] == EBML)
    return movies


# --- ffmpeg ----------------------------------------------------------------------

def run(cmd, **kw):
    """The command's output; an Error with the end of its messages if it fails."""
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0) if os.name == "nt" else 0
    return output_of(cmd, subprocess.run(cmd, capture_output=True, creationflags=flags, **kw))


def output_of(cmd, done):
    if done.returncode:
        raise Error("%s failed (%d): %s" % (cmd[0], done.returncode, done.stderr.decode(
            "utf-8", "replace").strip()[-600:]))
    return done.stdout.decode("utf-8", "replace")


STREAM_FIELDS = ("index,codec_type,codec_name,width,height,r_frame_rate,pix_fmt,"
                 "color_range,color_space,color_primaries,color_transfer")


def probe(path):
    """{"video": first video stream or None, "audio": [streams], "duration"}"""
    answer = json.loads(run(["ffprobe", "-v", "error", "-show_entries",
                             "stream=%s:format=duration" % STREAM_FIELDS, "-of", "json", path]))
    streams = {"video": [], "audio": []}
    for stream in answer.get("streams", []):
        streams.setdefault(stream.get("codec_type"), []).append(stream)
    video = streams["video"]
    return {"video": video[0] if video else None, "audio": streams["audio"],
            "duration": float(answer.get("format", {}).get("duration") or 0)}


def head_info(romfs, m, scratch):
    """probe() of the movie's first 64 KiB, enough for the video size."""
    data = read_at(os.path.join(romfs, m.romfs_file), m.offset, min(m.size, 0x10000) & ~15)
    if m.entry:
        data = o2n_cra.unscramble(m.entry[1], data)[0]
    sample = os.path.join(scratch, "head.webm")
    with open(sample, "wb") as f:
        f.write(data)
    return probe(sample)


def packets(path):
    """({stream index: packets}, the video's key frame times, probe())"""
    listing = run(["ffprobe", "-v", "error", "-show_entries",
                   "packet=stream_index,pts_time,flags", "-of", "csv=p=0", path])
    info = probe(path)
    video = info["video"]["index"]
    counts, key_times = {}, []
    for line in listing.splitlines():
        fields = line.split(",")
        if len(fields) >= 3:
            stream = int(fields[0])
            counts[stream] = counts.get(stream, 0) + 1
            if stream == video and "K" in fields[2]:
                key_times.append(fields[1])
    return counts, key_times, info


def rate(text):
    """An ffmpeg frame rate "num/den" as a number; 0 when there is none."""
    try:
        num, den = (text or "0/1").split("/")
        den = int(den)
        return int(num) / den if den else 0.0
    except ValueError:
        return 0.0


def faster_than(fps, video):
    """Whether --fps was given and the video has more frames a second."""
    return bool(fps) and rate(video.get("r_frame_rate")) > fps + 0.01


def target_size(w, h, mw, mh):
    """w x h shrunk into mw x mh, both even."""
    scale = min(1.0, mw / w, mh / h)
    return tuple(max(2, 2 * (int(side * scale) // 2)) for side in (w, h))


def cap_kbps(a, v):
    """The bitrate cap for a movie with video stream v, in kbit/s; 0: none."""
    if a.max_rate is not None:
        return int(round(a.max_rate * 1000))
    width, height = target_size(v["width"], v["height"], *a.max)
    fps = a.fps if faster_than(a.fps, v) else rate(v.get("r_frame_rate"))
    return int(round(AUTO_KBPS * width * height / AUTO_PIXELS * max(1.0, fps / AUTO_FPS)))


def wanted(a, v):
    """Whether the movie is to be re-encoded."""
    return v["width"] > a.max[0] or v["height"] > a.max[1] or faster_than(a.fps, v)


_FPS_MODE = {}  # ffmpeg executable -> its frame timing option


def fps_mode_opt(exe="ffmpeg"):
    """FFmpeg 5.1 renamed -vsync to -fps_mode; 4.4 (Ubuntu 22.04) stops on the
    new name. ffmpeg's own option list says which it knows."""
    option = _FPS_MODE.get(exe)
    if option is None:
        try:
            listing = run([exe, "-hide_banner", "-h", "full"])
        except (Error, OSError):
            listing = ""
        option = _FPS_MODE[exe] = "-fps_mode" if "-fps_mode" in listing else "-vsync"
    return option


COLOR_OPTIONS = (("color_range", "-color_range"), ("color_space", "-colorspace"),
                 ("color_primaries", "-color_primaries"), ("color_transfer", "-color_trc"))


def ffmpeg_args(a, info, keys, src, dst):
    """(the encode command, the new size). The words and their order decide the
    bytes that come out."""
    video = info["video"]
    width, height = target_size(video["width"], video["height"], *a.max)
    filters = ["scale=%d:%d:flags=lanczos" % (width, height), "format=yuv420p"]
    if faster_than(a.fps, video):
        filters.insert(0, "fps=%d" % a.fps)
    kbps = cap_kbps(a, video)
    cmd = "ffmpeg -hide_banner -nostdin -y -loglevel error".split()
    if a.hwdec == "vaapi":
        cmd.extend(("-hwaccel", "vaapi", "-hwaccel_device", a.vaapi_device))
    cmd.extend(("-i", src, "-map", "0", "-c:a", "copy", fps_mode_opt(), "passthrough",
                "-vf", ",".join(filters)))
    settings = (("-c:v", "libvpx-vp9"), ("-b:v", "%dk" % kbps if kbps else "0"),
                ("-crf", str(a.crf)), ("-deadline", "good"), ("-cpu-used", str(a.speed)),
                ("-row-mt", "1"), ("-tile-columns", "2"), ("-threads", str(a.threads)),
                ("-g", "600"), ("-auto-alt-ref", "1"), ("-lag-in-frames", "25"))
    for pair in settings:
        cmd.extend(pair)
    if keys:
        cmd.extend(("-force_key_frames", ",".join(keys)))
    # An RGB source's colour tags do not describe the YUV 4:2:0 output, which
    # then keeps the scaler's defaults.
    if video.get("color_space") != "gbr":
        for field, option in COLOR_OPTIONS:
            value = video.get(field)
            if value and value != "unknown":
                cmd.extend((option, value))
    cmd.extend(("-f", "webm", dst))
    return cmd, (width, height)


# --- Encoding -----------------------------------------------------------------------

def extract(romfs, m, src):
    """The movie's plain bytes into src, unless an earlier run left them."""
    if os.path.isfile(src) and os.path.getsize(src) == m.size:
        return
    with open(os.path.join(romfs, m.romfs_file), "rb") as f:
        if m.entry:
            data = o2n_cra.read(f, m.entry)  # verifies the archive's checksum
        else:
            f.seek(m.offset)
            data = f.read(m.size)
    replace_with(src, data)


def recipe(a, m, src):
    """All that an encode of src depends on. <encode>.json holds the recipe it
    was made by; with another one it is made again."""
    wanted = {name: getattr(a, name) for name in ("max", "crf", "speed", "fps")}
    wanted["max"] = list(a.max)
    wanted["max_rate"] = cap_kbps(a, m.info["video"]) / 1000
    wanted["src"] = os.path.getsize(src)
    return wanted


def kept(a, m, src, dst):
    """Is dst there, and made of src by the recipe that these options give?"""
    if not os.path.isfile(dst):
        return False
    try:
        with open(dst + ".json") as f:
            made_by = json.load(f)
        return made_by == recipe(a, m, src)
    except (OSError, ValueError):
        return False


def ssh(host, command):
    return ["ssh", "-o", "BatchMode=yes", host, command]


def encode_remote(a, m, src, dst, info, keys):
    base = a.remote_dir.rstrip("/")
    folders = (base + "/src", base + "/enc")
    remote_src, remote_dst = ("%s/%s" % (folder, m.id) for folder in folders)
    run(ssh(a.remote, "mkdir -p %s %s" % tuple(map(shlex.quote, folders))))
    there = subprocess.run(ssh(a.remote, "stat -c %%s %s" % shlex.quote(remote_src)),
                           capture_output=True, text=True)
    if there.returncode or there.stdout.strip() != str(os.path.getsize(src)):
        run(["scp", "-q", src, "%s:%s" % (a.remote, remote_src)])
    cmd = ffmpeg_args(a, info, keys, remote_src, remote_dst + ".part")[0]
    rename = "mv %s %s" % (shlex.quote(remote_dst + ".part"), shlex.quote(remote_dst))
    run(ssh(a.remote, shlex.join(cmd) + " && " + rename))
    run(["scp", "-q", "%s:%s" % (a.remote, remote_dst), dst + ".part"])


def encode_now(a, m, src, dst):
    _counts, keys, info = packets(src)
    if a.remote:
        encode_remote(a, m, src, dst, info, keys)
    else:
        cmd = ffmpeg_args(a, info, keys, src, dst + ".part")[0]
        output_of(cmd, a.guard.run(cmd))
    os.replace(dst + ".part", dst)


def encode(a, m, src, dst):
    """Re-encodes src to dst, unless an earlier encode still counts."""
    if not kept(a, m, src, dst):
        encode_now(a, m, src, dst)
        with open(dst + ".json", "w") as f:
            json.dump(recipe(a, m, src), f)


class TimeLeft:
    """Estimates the remaining encode time from the source sizes: (time so far)
    per byte done, times the bytes left. It says nothing before 1% is done.
    With several encodes side by side, starting the largest first keeps the
    estimate on the long side."""

    def __init__(self, costs):
        self.total = float(sum(costs))
        self.spent = 0.0
        self.t0 = time.monotonic()

    def done(self, cost):
        self.spent += cost

    def text(self, now=None):
        """", about N s left", or "" when there is nothing to say."""
        if now is None:
            now = time.monotonic()
        if self.total <= 0 or not 0.01 * self.total <= self.spent < self.total:
            return ""
        seconds = (now - self.t0) * (self.total - self.spent) / self.spent
        return ", about %d s left" % round(seconds)


# --- Verifying ------------------------------------------------------------------

def same_content(got, expected_from, fps, name):
    """got and expected_from are packets() of the new and the old movie."""
    counts, _, info = got
    old_counts, _, old_info = expected_from
    video, old_video = info["video"]["index"], old_info["video"]["index"]
    audio = sorted(n for i, n in counts.items() if i != video)
    old_audio = sorted(n for i, n in old_counts.items() if i != old_video)
    # At a lower --fps the video holds what the duration holds at that rate.
    frames = old_counts.get(old_video, 0)
    old_rate = rate(old_info["video"].get("r_frame_rate"))
    if fps and old_rate > fps + 0.01:
        frames = round(frames * fps / old_rate)
    if audio != old_audio or abs(counts.get(video, 0) - frames) > max(2, frames // 200):
        raise Error("%s: packets %s, the original has %s (video frames expected %d)"
                    % (name, counts, old_counts, frames))
    if abs(info["duration"] - old_info["duration"]) > 0.1:
        raise Error("%s: %.3f s, the original %.3f s"
                    % (name, info["duration"], old_info["duration"]))


def build_range(romfs, m, src, dst, work, fps):
    """The pack range of movie m from its encode, verified."""
    with open(src, "rb") as f:
        old = f.read()
    with open(dst, "rb") as f:
        new = f.read()
    if m.entry:
        stored, plain = cra_range(m.entry[1], new, old)
    else:
        stored = plain = fill_to(new, len(old), 16)
    # What the game will read: the range, then the rest of the old movie.
    patched = os.path.join(work, "check.webm")
    with open(patched, "wb") as f:
        f.write(plain)
        f.write(old[len(plain):])
    try:
        got = packets(patched)
        before = packets(src)
    finally:
        os.remove(patched)
    same_content(got, before, fps, m.path)
    original = read_at(os.path.join(romfs, m.romfs_file), m.offset, min(len(stored), CHECK))
    return {"path": m.romfs_file, "file_size": m.file_size, "offset": m.offset,
            "data": stored, "check": fnv64(original), "new": len(new), "info": got[2]}


# --- Command line -----------------------------------------------------------------

def parse_args():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    add = ap.add_argument
    add("romfs", help="the dump's romfs folder")
    add("work", help="work folder (originals, encodes; kept between runs)")
    add("--nro", action="append", default=[],
        help="a module holding a CRA archive's file table (o2n_cra.py)")
    add("--max", default="%dx%d" % MAX_SIZE, help="largest video size, at most 1280x720 "
                                                   "(the default)")
    add("--crf", type=int, default=30, help="libvpx-vp9 quality (default 30)")
    add("--speed", type=int, default=2, help="libvpx -cpu-used (default 2)")
    add("--fps", type=int, default=0,
        help="highest frame rate: faster movies are re-encoded too, with this "
             "many frames a second (default: kept)")
    add("--max-rate", type=float,
        help="video bitrate cap in Mbit/s (constrained quality); 0: none; default: "
             "4 for 1280x720 at 30 fps, scaled with the new video's pixels and its "
             "frame rate above 30")
    add("--threads", type=int, default=0,
        help="threads per encode (default: up to 8, some are left to other programs)")
    add("--jobs", type=int, default=0, help="encodes at once, at most (default 1 or 2)")
    add("--remote", help="ssh host to encode on")
    add("--remote-dir", default="o2n-movies", help="its work folder (default ~/o2n-movies)")
    add("--hwdec", choices=("none", "vaapi"), default="none",
        help="decode on the GPU (where the encode runs)")
    add("--vaapi-device", default="/dev/dri/renderD128")
    add("--only", action="append", default=[], help="only this movie (repeatable)")
    add("--list", action="store_true", help="list the movies and stop")
    add("--pack", help="output (default WORK/movies.pack)")
    add("--check", metavar="PACK",
        help="look only: does PACK have every movie that these options would re-encode from "
             "this dump? The answer is a line 'o2n_movies: check: {json}'")
    a = ap.parse_args()
    size = a.max.lower().split("x")
    try:
        width, height = a.max = tuple(int(side) for side in size)
    except ValueError:
        ap.error("--max takes WxH")
    if width < 16 or height < 16:
        ap.error("--max takes WxH")
    if width > MAX_SIZE[0] or height > MAX_SIZE[1]:
        ap.error("--max takes at most %dx%d" % MAX_SIZE)
    if a.max_rate is not None and not 0 <= a.max_rate <= 100:
        ap.error("--max-rate takes 0..100 (Mbit/s)")
    return a


def select(a, movies):
    """The movies to re-encode, each with its probe in .info."""
    chosen = []
    for m in movies:
        m.info = head_info(a.romfs, m, a.work)
        video = m.info["video"]
        named = not a.only or m.path in a.only or m.path.split("#")[-1] in a.only
        if video and named and wanted(a, video):
            chosen.append(m)
    return chosen


def list_movies(a, movies, big):
    faster = " or faster than %d fps" % a.fps if a.fps else ""
    say("%d WebM movies, %d larger than %dx%d%s (%.1f MiB)"
        % (len(movies), len(big), a.max[0], a.max[1], faster, sum(m.size for m in big) / MIB))
    for m in big:
        v = m.info["video"]
        print("  %-60s %4dx%-4d %s  %.1f MiB"
              % (m.path, v["width"], v["height"], v["r_frame_rate"], m.size / MIB))


def report_check(a, movies, big):
    try:
        report = check_pack(a.romfs, big, a.check)
    except (OSError, Error) as e:
        complain(e)
        return 1
    report["movies"] = len(movies)
    say("check: %s" % json.dumps(report, sort_keys=True))
    return 0


def encode_all(a, big, paths):
    """Encodes every movie, --jobs at once; returns how many failed."""
    # Kept encodes finish at once and are not part of the time estimate; the
    # others start largest first.
    old = {m.id for m in big if kept(a, m, *paths[m.id])}
    if old:
        say("%d of %d kept from an earlier run" % (len(old), len(big)))
    order = sorted(big, key=lambda m: (m.id not in old, -m.size))
    left = TimeLeft([m.size for m in big if m.id not in old])
    failed = 0

    def attempt(m):
        try:
            encode(a, m, *paths[m.id])
        except Error as e:
            return e
        return None

    for m, error in a.guard.each(order, lambda _m: 0 if a.remote else ENCODE_MEMORY, attempt):
        if error is not None:
            failed += 1
            complain("%s: %s" % (m.path, error))
            continue
        if m.id not in old:
            left.done(m.size)
        print("  encoded %s%s" % (m.path, left.text()))
    return failed


def set_guard(a):
    """The guard and, where they are not given, encodes at once and threads
    each. An encode on another machine leaves this one's processor alone."""
    allowed = default_jobs()
    a.jobs = a.jobs or max(1, min(2, allowed // 4))
    a.threads = a.threads or (8 if a.remote else max(1, min(8, allowed // a.jobs)))
    # Two spaces: not a message of the tool's own.
    a.guard = Guard(a.jobs, folder=a.work, say=lambda text: print("  " + text, flush=True))
    step_back()


def pack_movies(a, big, paths):
    ranges = []
    for m in big:
        r = build_range(a.romfs, m, *paths[m.id], a.work, a.fps)
        v = r["info"]["video"]
        print("  %-60s -> %dx%d %s, %.1f MiB (was %.1f), checked"
              % (m.path, v["width"], v["height"], v.get("r_frame_rate"), r["new"] / MIB,
                 m.size / MIB))
        ranges.append(r)
    out = a.pack or os.path.join(a.work, "movies.pack")
    write_pack(out, ranges)
    say("%s: %d range(s), %.1f MiB" % (out, len(ranges), os.path.getsize(out) / MIB))


def main():
    a = parse_args()
    for sub in ("src", "enc"):
        os.makedirs(os.path.join(a.work, sub), exist_ok=True)
    a.nro += saved_modules(a.romfs, a.nro)
    movies = find_movies(a.romfs, a.nro)
    big = select(a, movies)
    list_movies(a, movies, big)
    if a.check:
        return report_check(a, movies, big)
    if a.list or not big:
        return 0
    set_guard(a)
    paths = {m.id: tuple(os.path.join(a.work, sub, m.id) for sub in ("src", "enc")) for m in big}
    for m in big:
        extract(a.romfs, m, paths[m.id][0])
    failed = encode_all(a, big, paths)
    if failed:
        complain("%d encode(s) failed; no pack written" % failed)
        return 1
    pack_movies(a, big, paths)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (Error, NoRoom, o2n_cra.Error) as e:
        complain(e)
        sys.exit(1)
