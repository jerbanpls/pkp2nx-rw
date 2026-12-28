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

usage: o2n_movies.py [options] ROMFS WORK     (--help explains the options)

--check PACK prints one JSON line saying whether PACK has a range, at its place
in this dump, for every movie these options would re-encode. A pack made with a
lower bar or for another game update misses some; the size and frame rate its
movies were made with are not looked at.

Modules found in the modules folder beside ROMFS (sdftp.py pull-modules) count
as --nro. The pack is WORK/movies.pack or --pack; sdftp.py push-movies
<profile> uploads it (the profile's movie_pack).
"""
import argparse
import collections
import contextlib
import dataclasses
import errno
import json
import operator
import os
import shlex
import shutil
import struct
import subprocess
import sys
import time
from pathlib import Path
from typing import NamedTuple

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, "..", "shaders"), HERE]
import o2n_cra  # noqa: E402
from o2n_guard import DRIVE_ROOM, GIB, MIB, Guard, NoRoom, default_jobs, step_back  # noqa: E402
from o2n_place import put_in_place  # noqa: E402
from o2n_shextract import saved_modules  # noqa: E402

# WebM (EBML) element IDs.
EBML = bytes.fromhex("1a45dfa3")
SEGMENT = bytes.fromhex("18538067")
VOID = b"\xec"
VOID_HEADER = 9  # the ID and an 8-byte size

# movies.pack: the head, an entry for each Range, then their data in 16s.
PACK_HEAD = struct.Struct("<8sII")          # magic, ranges, size of an entry
PACK_ENTRY = struct.Struct("<256s5Q24x")    # the fields of a Range
PACK_MAGIC = b"O2NROVL1"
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
    """Says why there is no movie or no pack; one line for the player."""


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


def replace_with(path, pieces):
    """Writes the pieces to path by way of a temporary file, which does not
    stay when that fails: it would keep a full drive full."""
    part = path + ".tmp"
    try:
        with open(part, "wb") as f:
            f.writelines(pieces)
        put_in_place(part, path)
    except BaseException:
        with contextlib.suppress(OSError):
            os.remove(part)
        raise


# --- WebM ----------------------------------------------------------------------

class Segment(NamedTuple):
    """The element of a WebM file that has everything but the short header."""
    field: int   # where its size is written
    width: int   # in how many bytes
    size: int    # of its contents, which follow; None: "unknown", up to the end

    @property
    def start(self):
        return self.field + self.width


def read_size(data, at):
    """An EBML size: (how many bytes it takes, its value or None for
    "unknown"). As many zero bits as lead the first byte, so many bytes follow
    it; the one after them is a mark, and the rest is the number."""
    lead = data[at] if at < len(data) else 0
    width = 9 - lead.bit_length()
    if width > 8 or len(data) < at + width:
        raise Error("not a whole WebM file (it has no size at 0x%x)" % at)
    ones = (1 << 7 * width) - 1
    value = int.from_bytes(data[at:at + width], "big") & ones
    return width, None if value == ones else value


def wide_size(value):
    """The 8-byte form of an EBML size."""
    return struct.pack(">Q", 1 << 56 | value)


def segment(data):
    at = 0
    for name in (EBML, SEGMENT):
        if not data.startswith(name, at):
            raise Error("not a WebM file (0x%x is no %s)" % (at, name.hex()))
        found = Segment(at + 4, *read_size(data, at + 4))
        at = found.start + (found.size or 0)
    return found


def fill_to(new, total):
    """The first bytes of a `total` byte movie that begins with the WebM `new`:
    `new` with its Segment size reaching to `total`, then the header of a Void
    element over everything after it, padded to whole blocks of an archive.
    Only these bytes differ from the old movie; what follows is Void contents."""
    where = segment(new)
    if where.size is not None:
        if where.width != 8:
            raise Error("the new movie's Segment has no room for another size")
        if where.start + where.size != len(new):
            raise Error("the new movie's Segment is not its last element")
        new = new[:where.field] + wide_size(total - where.start) + new[where.start:]
    void = total - len(new) - VOID_HEADER
    if void < 2 * o2n_cra.BLOCK:
        raise Error("the new movie has %d bytes, the old one only %d" % (len(new), total))
    head = new + VOID + wide_size(void)
    return head + bytes(-len(head) % o2n_cra.BLOCK)


# --- CRA -----------------------------------------------------------------------

def word_sum(plain, word):
    """The first (0) or second (1) 64-bit words of all 16-byte blocks added
    up. An archive's checksum is made of one of the two."""
    return sum(struct.unpack("<%dQ" % (len(plain) // 8), plain)[word::2]) & MASK64


def balanced(begin, old, word):
    """`begin` and a block more, inside the Void, that makes its sum the one of
    as many bytes of `old`: (the bytes, their sum)."""
    size = len(begin) + o2n_cra.BLOCK
    if size > len(old) // o2n_cra.BLOCK * o2n_cra.BLOCK:
        raise Error("the new movie leaves no block of the old one to balance the checksum")
    wanted = word_sum(old[:size], word)
    block = [0, 0]
    block[word] = (wanted - word_sum(begin, word)) & MASK64
    return begin + struct.pack("<2Q", *block), wanted


def fill_member(path, new, old):
    """fill_to for a movie inside an archive, the member `path` with the plain
    bytes `old`: (plain, as the archive stores them). The game compares the
    checksum of the whole member, so that must not change."""
    cipher = o2n_cra.Cipher(path)
    plain, checksum = balanced(fill_to(new, len(old)), old, cipher.summed_word)
    stored = cipher.encode(plain)
    if cipher.decode(stored) != (plain, checksum):
        raise Error("%s: scrambled and unscrambled it is another movie" % path)
    return plain, stored


# --- The pack ------------------------------------------------------------------

class Range(NamedTuple):
    """Bytes of a RomFS file that the pack has others for."""
    path: str
    file_size: int   # of the whole file
    offset: int      # in the file
    length: int
    check: int       # original_sum of what the game has there
    place: int = 0   # of the other bytes in the pack

    def entry(self, place):
        """The table's bytes for it, with its data at `place`."""
        name = self.path.encode()
        # The runtime needs a zero byte after the name.
        if name.startswith(b"/") or not 0 < len(name) < 256:
            raise Error("a movie pack cannot hold the path %r" % self.path)
        return PACK_ENTRY.pack(name, self.file_size, self.offset, self.length, place, self.check)


def pack_pieces(ranges):
    """The bytes of the pack, in pieces, that has these (Range, data) pairs, in
    the order the runtime searches: by path, then offset."""
    place = PACK_HEAD.size + PACK_ENTRY.size * len(ranges)
    table, contents = [], []
    path, end = None, 0  # of the range before
    for one, data in sorted(ranges, key=lambda pair: (pair[0].path, pair[0].offset)):
        if one.path == path and one.offset < end:
            raise Error("two ranges for the same bytes of %s" % path)
        path, end = one.path, one.offset + one.length
        gap = -place % 16
        table.append(one.entry(place + gap))
        contents += (bytes(gap), data)
        place += gap + one.length
    return [PACK_HEAD.pack(PACK_MAGIC, len(table), PACK_ENTRY.size), *table, *contents]


def packed_ranges(pack):
    """Every Range in the table of a pack file."""
    with open(pack, "rb") as f:
        head = f.read(PACK_HEAD.size)
        if len(head) < PACK_HEAD.size or not head.startswith(PACK_MAGIC):
            raise Error("%s: this is no movie pack" % pack)
        _magic, count, entry_size = PACK_HEAD.unpack(head)
        if count > MAX_RANGES or entry_size != PACK_ENTRY.size:
            raise Error("%s: a movie pack of a kind that this version does not know" % pack)
        table = f.read(count * entry_size)
    if len(table) < count * entry_size:
        raise Error("%s: the file ends inside its table" % pack)
    return [Range(name.split(b"\0")[0].decode(errors="replace"), size, offset, length, check, place)
            for name, size, offset, length, place, check in PACK_ENTRY.iter_unpack(table)]


def check_pack(romfs, needed, pack):
    """Which of the needed movies the pack lacks, and which it has a range for
    that was made from other bytes (file size or check differ)."""
    have = {(one.path, one.offset): one for one in packed_ranges(pack)}
    report = {"wanted": len(needed), "ranges": len(have), "missing": [], "stale": []}
    for movie in needed:
        found = have.get((movie.romfs_file, movie.offset))
        if found is None:
            report["missing"].append(movie.path)
        elif found.file_size != movie.file_size or \
                found.check != original_sum(romfs, movie, found.length):
            report["stale"].append(movie.path)
    return report


# --- Finding the movies ----------------------------------------------------------

@dataclasses.dataclass
class Movie:
    path: str         # what it is called: its RomFS path, or archive#member
    romfs_file: str   # the file of the RomFS that has it,
    file_size: int    # how large that is,
    offset: int       # and where in there it begins
    size: int
    entry: tuple = None  # of o2n_cra, for one in an archive
    video: dict = None   # ffprobe's description of its picture (select)

    @property
    def id(self):
        """The name of its work files."""
        return self.path.translate({ord("/"): "__", ord("#"): "@"})


def original_sum(romfs, movie, length):
    """The check for a range of that length: over the start of what the game
    has in its place."""
    return fnv64(read_at(os.path.join(romfs, movie.romfs_file), movie.offset, min(length, CHECK)))


def load_indexes(modules):
    """A game saves several modules; those holding an archive table count."""
    for path in modules:
        with contextlib.suppress(o2n_cra.Error):
            yield o2n_cra.Index(path)


def archive_entries(indexes, size):
    """The first file table that can be read and fits into an archive of `size`
    bytes. The others belong to other versions of the game."""
    for index in indexes:
        with contextlib.suppress(ValueError, IndexError, struct.error):
            entries = index.files()
            if entries and all(e[3] + e[2] <= size for e in entries):
                return entries
    return None


def archive_movies(full, name, indexes):
    size = os.path.getsize(full)
    entries = archive_entries(indexes, size)
    if not entries:
        raise Error("%s: the list of this archive's files is in none of the game's modules "
                    "here; get them from the console (sdftp.py pull-modules)" % name)
    with open(full, "rb") as archive:
        return [Movie("%s#%s" % (name, entry.path), name, size, entry.offset, entry.size, entry)
                for entry in entries if entry.first_block(archive).startswith(EBML)]


def movies_of(full, name, indexes):
    """The movies in one file of the RomFS: itself, or members of an archive."""
    kind = read_at(full, 0, 4)
    if kind == EBML:
        size = os.path.getsize(full)
        return [Movie(name, name, size, 0, size)]
    return archive_movies(full, name, indexes) if kind == o2n_cra.MAGIC else []


def find_movies(romfs, modules):
    """All movies of a dump. modules: the .nro files that may list an archive's."""
    # Never answer "no movies" for a folder or archive that cannot be read:
    # the app would take it as "nothing needs re-encoding".
    if not os.path.isdir(romfs):
        raise Error("%s is not a folder, so its movies cannot be counted" % romfs)
    indexes = list(load_indexes(modules))
    movies = []
    for folder, subfolders, names in os.walk(romfs):
        subfolders.sort()
        for full in (os.path.join(folder, name) for name in sorted(names)):
            relative = os.path.relpath(full, romfs).replace(os.sep, "/")
            movies += movies_of(full, relative, indexes)
    return movies


# --- ffmpeg ----------------------------------------------------------------------

def run(cmd):
    """The command's output; an Error with the end of its messages if it fails."""
    return output_of(cmd, subprocess.run(
        cmd, capture_output=True, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)))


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


def picture(romfs, movie, scratch):
    """The video stream of a movie, from its first 64 KiB: that has the size and
    the frame rate."""
    begin = read_at(os.path.join(romfs, movie.romfs_file), movie.offset,
                    min(movie.size // 16 * 16, 0x10000))
    if movie.entry:
        begin = o2n_cra.unscramble(movie.entry[1], begin)[0]
    path = os.path.join(scratch, "head.webm")
    with open(path, "wb") as f:
        f.write(begin)
    return probe(path)["video"]


class Content(NamedTuple):
    """What a movie holds, to compare the new one with the old one."""
    info: dict       # probe()
    packets: dict    # {stream index: how many}
    key_times: list  # of the video's key frames, as ffprobe writes them

    @property
    def video_index(self):
        return self.info["video"]["index"]


def content(path):
    listing = run(["ffprobe", "-v", "error", "-show_entries",
                   "packet=stream_index,pts_time,flags", "-of", "csv=p=0", path])
    rows = [row for row in (line.split(",") for line in listing.splitlines()) if len(row) >= 3]
    found = Content(probe(path), collections.Counter(int(row[0]) for row in rows), [])
    found.key_times.extend(row[1] for row in rows
                           if int(row[0]) == found.video_index and "K" in row[2])
    return found


def rate(text):
    """An ffmpeg frame rate "num/den" as a number; 0 when there is none."""
    with contextlib.suppress(ValueError, ZeroDivisionError):
        num, den = map(int, (text or "").split("/"))
        return num / den
    return 0.0


def faster_than(fps, video):
    """Whether --fps was given and the video has more frames a second."""
    return bool(fps) and rate(video.get("r_frame_rate")) > fps + 0.01


def target_size(w, h, mw, mh):
    """w x h shrunk into mw x mh, both even."""
    scale = min(1.0, mw / w, mh / h)
    return tuple(max(2, 2 * (int(side * scale) // 2)) for side in (w, h))


def cap_kbps(a, video):
    """The bitrate cap for a movie with this video stream, in kbit/s; 0: none."""
    if a.max_rate is None:
        width, height = target_size(video["width"], video["height"], *a.max)
        fps = a.fps if faster_than(a.fps, video) else rate(video.get("r_frame_rate"))
        return round(AUTO_KBPS * width * height / AUTO_PIXELS * max(1.0, fps / AUTO_FPS))
    return round(1000 * a.max_rate)


def too_much(a, video):
    """Whether a movie is larger or faster than the options allow."""
    return any(video[side] > most for side, most in zip(("width", "height"), a.max)) or \
        faster_than(a.fps, video)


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


def encode_command(a, video, keys, src, dst):
    """ffmpeg's command line. The words and their order decide the bytes that
    come out."""
    width, height = target_size(video["width"], video["height"], *a.max)
    filters = ["scale=%d:%d:flags=lanczos" % (width, height), "format=yuv420p"]
    if faster_than(a.fps, video):
        filters.insert(0, "fps=%d" % a.fps)
    kbps = cap_kbps(a, video)
    decoders = {"none": (), "vaapi": ("-hwaccel", "vaapi", "-hwaccel_device", a.vaapi_device)}
    cmd = "ffmpeg -hide_banner -nostdin -y -loglevel error".split()
    cmd.extend(decoders[a.hwdec])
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
    return cmd


# --- Encoding -----------------------------------------------------------------------

def is_extracted(movie, src):
    return os.path.isfile(src) and os.path.getsize(src) == movie.size


def check_room(a, missing):
    """Refuses to start on originals that the drive cannot take."""
    need, free = sum(movie.size for movie in missing), shutil.disk_usage(a.work).free
    if missing and free < need + DRIVE_ROOM:
        raise NoRoom("the drive of the work folder has %.1f GiB free, the movies need %.1f. "
                     "Make room and start again" % (free / GIB, (need + DRIVE_ROOM) / GIB))


def extract(romfs, movie, src):
    """The movie's plain bytes into src, unless an earlier run left them."""
    if is_extracted(movie, src):
        return
    with open(os.path.join(romfs, movie.romfs_file), "rb") as f:
        if movie.entry:
            data = movie.entry.data(f)  # verifies the archive's checksum
        else:
            f.seek(movie.offset)
            data = f.read(movie.size)
    replace_with(src, [data])


def recipe(a, movie, src):
    """All that an encode of src depends on. It is written beside the encode; if
    these options give another one, the movie is encoded again."""
    plain = {option: getattr(a, option) for option in ("crf", "speed", "fps")}
    return {"max": list(a.max), **plain,
            "max_rate": cap_kbps(a, movie.video) / 1000, "src": os.path.getsize(src)}


def is_encoded(a, movie, src, dst):
    """Whether an earlier run made dst just as this one would."""
    with contextlib.suppress(OSError, ValueError), open(dst + ".json") as f:
        return os.path.isfile(dst) and json.load(f) == recipe(a, movie, src)
    return False


def ssh(host, command):
    return ["ssh", "-o", "BatchMode=yes", host, command]


def encode_remote(a, movie, src, part, before):
    base = a.remote_dir.rstrip("/")
    folders = (base + "/src", base + "/enc")
    remote_src, remote_dst = ("%s/%s" % (folder, movie.id) for folder in folders)
    run(ssh(a.remote, "mkdir -p %s %s" % tuple(map(shlex.quote, folders))))
    there = subprocess.run(ssh(a.remote, "stat -c %%s %s" % shlex.quote(remote_src)),
                           capture_output=True, text=True)
    if there.returncode or there.stdout.strip() != str(os.path.getsize(src)):
        run(["scp", "-q", src, "%s:%s" % (a.remote, remote_src)])
    cmd = encode_command(a, before.info["video"], before.key_times, remote_src,
                         remote_dst + ".part")
    rename = "mv %s %s" % (shlex.quote(remote_dst + ".part"), shlex.quote(remote_dst))
    run(ssh(a.remote, shlex.join(cmd) + " && " + rename))
    run(["scp", "-q", "%s:%s" % (a.remote, remote_dst), part])


def encode(a, movie, src, dst):
    """Encodes src to dst, unless that was done before."""
    if is_encoded(a, movie, src, dst):
        return
    before, part = content(src), dst + ".part"
    if a.remote:
        encode_remote(a, movie, src, part, before)
    else:
        cmd = encode_command(a, before.info["video"], before.key_times, src, part)
        output_of(cmd, a.guard.run(cmd))
    put_in_place(part, dst)
    with open(dst + ".json", "w") as f:
        json.dump(recipe(a, movie, src), f)


def time_left(seconds, done, total):
    """The end of a progress line: how long the rest takes, if it goes on as it
    did for the bytes that are done. Nothing before 1% of them. With several
    encodes side by side, starting the largest first keeps this on the long
    side."""
    if 0.01 * total <= done < total:
        return ", about %d s left" % round(seconds / done * (total - done))
    return ""


# --- Verifying ------------------------------------------------------------------

def same_content(new, old, fps, name):
    """An Error unless the new movie has the packets and the duration of the
    old one."""
    def others(movie):
        return sorted(count for i, count in movie.packets.items() if i != movie.video_index)

    # At a lower --fps the video holds what the duration holds at that rate.
    frames = old.packets[old.video_index]
    if faster_than(fps, old.info["video"]):
        frames = round(frames * fps / rate(old.info["video"]["r_frame_rate"]))
    off = abs(new.packets[new.video_index] - frames)
    if others(new) != others(old) or off > max(2, frames // 200):
        raise Error("%s: packets %s, the original has %s (video frames expected %d)"
                    % (name, dict(new.packets), dict(old.packets), frames))
    if abs(new.info["duration"] - old.info["duration"]) > 0.1:
        raise Error("%s: %.3f s, the original %.3f s"
                    % (name, new.info["duration"], old.info["duration"]))


def build_range(a, movie, src, dst):
    """((the movie's Range, its data), what the new movie holds). The movie is
    checked in the form in which the game will read it: the range, then what is
    left of the old one."""
    old, new = (Path(path).read_bytes() for path in (src, dst))
    if movie.entry:
        plain, stored = fill_member(movie.entry[1], new, old)
    else:
        plain = stored = fill_to(new, len(old))
    trial = Path(a.work, "check.webm")
    trial.write_bytes(plain + old[len(plain):])
    try:
        made = content(str(trial))
        same_content(made, content(src), a.fps, movie.path)
    finally:
        trial.unlink()
    place = Range(movie.romfs_file, movie.file_size, movie.offset, len(stored),
                  original_sum(a.romfs, movie, len(stored)))
    return (place, stored), made


# --- Command line -----------------------------------------------------------------

def video_size(text):
    """--max: WIDTHxHEIGHT as two numbers."""
    parts = text.lower().split("x")
    if len(parts) != 2 or not all(part.isdecimal() for part in parts):
        raise argparse.ArgumentTypeError("%r is not WIDTHxHEIGHT" % text)
    width, height = map(int, parts)
    if min(width, height) < 16:
        raise argparse.ArgumentTypeError("at least 16x16")
    if width > MAX_SIZE[0] or height > MAX_SIZE[1]:
        raise argparse.ArgumentTypeError("the console plays %dx%d at most" % MAX_SIZE)
    return width, height


def megabits(text):
    """--max-rate"""
    value = float(text)
    if 0 <= value <= 100:
        return value
    raise argparse.ArgumentTypeError("a number of Mbit/s from 0 to 100")


def parse_args():
    ap = argparse.ArgumentParser(description="Makes a movie pack: a dump's large movies again, "
                                             "in a size the console can play.")
    ap.add_argument("romfs", help="the folder romfs of the dump")
    ap.add_argument("work", help="a folder for the originals and the encodes; with the same one "
                                 "a later run goes on where this one stopped")

    what = ap.add_argument_group("which movies")
    what.add_argument("--max", type=video_size, default="%dx%d" % MAX_SIZE, metavar="WxH",
                      help="those that are larger (default and maximum: %(default)s)")
    what.add_argument("--fps", type=int, default=0,
                      help="also those with more frames a second; they get this many")
    what.add_argument("--only", action="append", default=[], metavar="PATH",
                      help="of these just this one; may be given again")
    what.add_argument("--nro", action="append", default=[],
                      help="a module of the game, if its movies are in a CRA archive")

    how = ap.add_argument_group("how they are encoded")
    how.add_argument("--crf", type=int, default=30, help="VP9 quality, lower is better (%(default)s)")
    how.add_argument("--speed", type=int, default=2,
                     help="libvpx's -cpu-used, higher is faster and worse (%(default)s)")
    how.add_argument("--max-rate", type=megabits, metavar="MBIT",
                     help="the most Mbit/s, 0 for no limit. Without it %g for 1280x720 with up to "
                          "%d frames a second, less for smaller and more for faster movies"
                          % (AUTO_KBPS / 1000, AUTO_FPS))
    how.add_argument("--threads", type=int, default=0,
                     help="for each encode (up to 8, some are left to other programs)")
    how.add_argument("--jobs", type=int, default=0,
                     help="encodes side by side, at most (1 or 2)")
    how.add_argument("--hwdec", choices=("none", "vaapi"), default="none",
                     help="lets the graphics card read the old movie")
    how.add_argument("--vaapi-device", default="/dev/dri/renderD128", help="which card (%(default)s)")
    how.add_argument("--remote", metavar="HOST", help="encode on another computer, over ssh")
    how.add_argument("--remote-dir", default="o2n-movies", help="the work folder there (~/%(default)s)")

    result = ap.add_argument_group("result")
    result.add_argument("--pack", help="the file to write (default: movies.pack in the work folder)")
    result.add_argument("--list", action="store_true", help="only say which movies it would be")
    result.add_argument("--check", metavar="PACK",
                        help="only say whether this pack has all of them, in one line "
                             "'o2n_movies: check: {json}'")
    return ap.parse_args()


def select(a, movies):
    """The movies to re-encode; each has its .video then."""
    def named(movie):
        return not a.only or not {movie.path, movie.path.split("#")[-1]}.isdisjoint(a.only)

    for movie in movies:
        movie.video = picture(a.romfs, movie, a.work)
    return [movie for movie in movies
            if movie.video and named(movie) and too_much(a, movie.video)]


def list_movies(a, count, big):
    faster = " or faster than %d fps" % a.fps if a.fps else ""
    say("%d WebM movies, %d larger than %dx%d%s (%.1f MiB)"
        % (count, len(big), *a.max, faster, sum(movie.size for movie in big) / MIB))
    for movie in big:
        print("  %-60s %4dx%-4d %s  %.1f MiB"
              % (movie.path, movie.video["width"], movie.video["height"],
                 movie.video["r_frame_rate"], movie.size / MIB))


def report_check(a, count, big):
    try:
        report = check_pack(a.romfs, big, a.check)
    except (OSError, Error) as problem:
        complain(problem)
        return 1
    say("check: %s" % json.dumps(dict(report, movies=count), sort_keys=True))
    return 0


def encode_all(a, big, paths):
    """Encodes every movie, --jobs at once; returns how many failed."""
    ready = [movie for movie in big if is_encoded(a, movie, *paths(movie))]
    if ready:
        # Two spaces: the app takes a line of the tool's own for an error.
        print("  %d of %d kept from an earlier run" % (len(ready), len(big)))
        for movie in ready:
            print("  encoded %s" % movie.path)
    # Largest first, see time_left.
    todo = sorted((movie for movie in big if movie not in ready),
                  key=operator.attrgetter("size"), reverse=True)
    total, done, failed = sum(movie.size for movie in todo), 0, 0
    began = time.monotonic()

    def attempt(movie):
        try:
            encode(a, movie, *paths(movie))
        except Error as problem:
            return problem
        return None

    for movie, problem in a.guard.each(todo, lambda _movie: 0 if a.remote else ENCODE_MEMORY,
                                       attempt):
        if problem is not None:
            failed += 1
            complain("%s: %s" % (movie.path, problem))
            continue
        done += movie.size
        left = time_left(time.monotonic() - began, done, total)
        print("  encoded %s%s" % (movie.path, left))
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
    for movie in big:
        packed, made = build_range(a, movie, *paths(movie))
        ranges.append(packed)
        video = made.info["video"]
        print("  %-60s -> %dx%d %s, %.1f MiB (was %.1f), checked"
              % (movie.path, video["width"], video["height"], video.get("r_frame_rate"),
                 os.path.getsize(paths(movie)[1]) / MIB, movie.size / MIB))
    pack = a.pack or os.path.join(a.work, "movies.pack")
    replace_with(pack, pack_pieces(ranges))
    say("%s: %d range(s), %.1f MiB" % (pack, len(ranges), os.path.getsize(pack) / MIB))


def main():
    a = parse_args()
    originals, encodes = (os.path.join(a.work, name) for name in ("src", "enc"))
    for folder in (originals, encodes):
        os.makedirs(folder, exist_ok=True)

    def paths(movie):
        return os.path.join(originals, movie.id), os.path.join(encodes, movie.id)

    movies = find_movies(a.romfs, a.nro + saved_modules(a.romfs, a.nro))
    big = select(a, movies)
    list_movies(a, len(movies), big)
    if a.check:
        return report_check(a, len(movies), big)
    if a.list or not big:
        return 0
    set_guard(a)
    check_room(a, [movie for movie in big if not is_extracted(movie, paths(movie)[0])])
    for movie in big:
        extract(a.romfs, movie, paths(movie)[0])
    failed = encode_all(a, big, paths)
    if failed:
        complain("%d encode(s) failed; no pack written" % failed)
        return 1
    pack_movies(a, big, paths)
    return 0


def drive_problem(problem):
    """An OSError in words."""
    if problem.errno in (errno.ENOSPC, getattr(errno, "EDQUOT", errno.ENOSPC)):
        return "the drive is full. Make room and start again; what is finished is kept"
    name = os.path.basename(str(problem.filename or ""))
    return "%s%s" % (problem.strerror or problem, ": " + name if name else "")


def main_or_reason():
    """main(); what stops it is one line for the app, its exit status 1."""
    try:
        return main()
    except (Error, NoRoom, o2n_cra.Error) as problem:
        complain(problem)
    except OSError as problem:
        complain(drive_problem(problem))
    return 1


if __name__ == "__main__":
    sys.exit(main_or_reason())
