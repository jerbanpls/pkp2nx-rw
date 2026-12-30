# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Shader pack files (include/o2n/nvn_pack.h): reading them, writing them in
their plain or their small form, and one form made from the other. What is in
a shader is o2n_shpack.py's matter."""
import contextlib
import mmap
import os
import shutil
import struct
import tempfile
from collections import namedtuple

import o2n_smallpack as small
from o2n_place import put_in_place, remove_patiently

PACK_MAGIC = b"O2NSHPK1"
MOST_FILES = 8
PACK_HEAD = struct.Struct("<8sII")  # magic, shaders, scratch word
PLACE = struct.Struct("<QII")       # key, offset, size
SHADER_HEAD = struct.Struct("<7Bx")  # stage, four pair counts, flags, bank 2 records
BANK2_RECORD = struct.Struct("<BBHH")
SCRATCH_KNOWN = 1 << 31             # in the scratch word: it was filled in
DKSH_MAGIC = 0x48534B44
DKSH_HEAD = struct.Struct("<6I")    # magic, head, control, code sizes, programs' place, count
COMPUTE = 5                         # a compute shader's stage


def beside(pack, name):
    return os.path.join(os.path.dirname(os.path.abspath(pack)), name)


def mib(size):
    return size / 2**20


# ---- DKSH modules (deko3d's dksh.h) ----

def valid_dksh(module):
    if len(module) < DKSH_HEAD.size:
        return False
    magic, head, control, code, _programs, count = DKSH_HEAD.unpack_from(module)
    return (magic, head, count) == (DKSH_MAGIC, DKSH_HEAD.size, 1) and \
        0 < code <= len(module) - control


def program_word(module, at):
    """The 32-bit word at byte `at` of the module's program record, None when
    the bytes end before it."""
    if len(module) < DKSH_HEAD.size:
        return None
    at += DKSH_HEAD.unpack_from(module)[4]
    return struct.unpack_from("<I", module, at)[0] if at + 4 <= len(module) else None


def scratch_of(module):
    return program_word(module, 20) or 0


# ---- one shader in a pack ----

def module_place(shader):
    """Where the module starts in a pack's shader."""
    _stage, cb, tx, im, sb, _flags, bank2 = SHADER_HEAD.unpack_from(shader)
    end = SHADER_HEAD.size + 2 * (cb + tx + im + sb) + BANK2_RECORD.size * bank2
    return end + -end % 8


def shader_scratch(shader):
    return scratch_of(shader[module_place(shader):])


def graphics_scratch(shaders):
    return max((shader_scratch(s) for s in shaders if s[0] != COMPUTE), default=0)


# ---- pack files ----

def pack_file(pack, number):
    stem = pack[:-len(".pack")] if pack.endswith(".pack") else pack
    return "%s.%d.pack" % (stem, number) if number else pack


def pack_files(pack):
    """The files of a pack that are there: up to the first missing one."""
    for number in range(MOST_FILES):
        path = pack_file(pack, number)
        if not os.path.exists(path):
            return
        yield path


class BadPack(ValueError):
    """A pack that cannot be read, and why. Ends the program where it is one
    that the command line names."""


class NotAPack(BadPack):
    """The file does not begin as a shader pack does."""

    def __str__(self):
        return "%s: not a shader pack" % self.args[0]


class PackReader:
    """One open pack file: its scratch word and its shaders' places, whose
    sizes are those in the file. `coder` is None for a plain one."""

    def __init__(self, path):
        self.path = path
        self.file = open(path, "rb")
        try:
            head = self.file.read(PACK_HEAD.size)
            if len(head) < PACK_HEAD.size or not head.startswith((PACK_MAGIC, small.MAGIC)):
                raise NotAPack(path)
            magic, count, self.scratch = PACK_HEAD.unpack(head)
            self.coder = self.small_coder() if magic == small.MAGIC else None
            places = self.file.read(count * PLACE.size)
            if len(places) != count * PLACE.size:
                raise BadPack("%s: cut short" % path)
            self.places = [("%016x" % key, at, size)
                           for key, at, size in PLACE.iter_unpack(places)]
        except BaseException:
            self.file.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def close(self):
        self.file.close()

    def small_coder(self):
        """After the head: the shared words. Goes on at the index."""
        if not small.zstd:
            raise BadPack("%s is a small pack: reading it takes Python 3.14, or the "
                          "backports.zstd package" % self.path)
        place = self.file.read(small.SHARED_PLACE.size)
        if len(place) < small.SHARED_PLACE.size:
            raise BadPack("%s: cut short" % self.path)
        index = self.file.tell()
        shared = self.stored(*small.SHARED_PLACE.unpack(place))
        self.file.seek(index)
        return small.Coder(shared)

    def stored(self, at, size):
        """Bytes of the file."""
        self.file.seek(at)
        found = self.file.read(size)
        if len(found) != size:
            raise BadPack("%s: cut short" % self.path)
        return found

    def shader(self, at, size):
        found = self.stored(at, size)
        try:
            return self.coder.unpack(found) if self.coder else found
        except ValueError as why:
            raise BadPack("%s: %s" % (self.path, why)) from None

    def start(self, at, size, length):
        """The shader's first bytes, at least `length` of them if it has so many."""
        if not self.coder:
            return self.stored(at, min(size, length))
        try:
            return self.coder.start(self.stored(at, size), length)
        except ValueError as why:
            raise BadPack("%s: %s" % (self.path, why)) from None


def each_shader(pack):
    """(key, its bytes) of a whole pack, one at a time."""
    found = set()
    for path in pack_files(pack):
        with PackReader(path) as part:
            for key, at, size in part.places:
                if key not in found:
                    found.add(key)
                    yield key, part.shader(at, size)
    if not found and not os.path.exists(pack):
        raise BadPack("%s: no such pack" % pack)


def all_shaders(pack):
    """{key: its bytes}, all in memory: for a small pack."""
    return dict(each_shader(pack))


def fresh(path):
    """Where the new file is until it takes the place of `path`."""
    return path + ".tmp"


def write_fresh(path, pieces):
    try:
        with open(fresh(path), "wb") as f:
            f.writelines(pieces)
    except OSError:  # a full drive: the half file goes, what was there stays
        with contextlib.suppress(OSError):
            os.remove(fresh(path))
        raise


def replace_file(path, pieces):
    """The file has all of the pieces or stays what it was."""
    write_fresh(path, pieces)
    put_in_place(fresh(path), path)


def holds(path, pieces, size):
    """Whether the file already is these pieces. Then it is not written: a new
    date would make the app copy it to the console again."""
    try:
        with open(path, "rb") as f:
            return os.fstat(f.fileno()).st_size == size and \
                all(f.read(len(piece)) == piece for piece in pieces)
    except OSError:
        return False


# A shader on its way into a file: the scratch it needs of the graphics queue, and
# its bytes as the file has them. Shaders that are alike share one `stored`.
Entry = namedtuple("Entry", "key scratch stored")


class Plain:
    """The form of a pack file that has its shaders as they are."""

    shared = None

    @staticmethod
    def entries(shaders):
        return [Entry(key, graphics_scratch([shader]), shader) for key, shader in shaders]


class Small:
    """The small form. `old` is the small pack that this one replaces, if there
    is one: what it has packed already is taken over, with its shared words."""

    def __init__(self, spool, old=None):
        self.spool, self.old = spool, {}
        self.reader = self.coder = None
        if old and small.zstd and is_small(old) and (reader := self.whole(old)):
            self.reader = reader
            self.coder = self.reader.coder
            self.old = {key: (at, size) for key, at, size in self.reader.places}

    @staticmethod
    def whole(old):
        """Its reader, or None if the file ends too soon: then all is packed anew."""
        try:
            reader = PackReader(old)
        except BadPack as e:
            print("o2n_shpack: %s; it is not used again" % e, flush=True)
            return None
        end = max((at + size for _, at, size in reader.places), default=0)
        if end <= os.path.getsize(old):
            return reader
        reader.close()
        print("o2n_shpack: %s is cut short; it is not used again" % old, flush=True)
        return None

    @property
    def shared(self):
        return self.coder.shared

    def close(self):
        if self.reader:
            self.reader.close()
        self.spool.close()

    def packed(self, item):
        """(key, scratch, digest, its frame or None if one like it is there)."""
        key, shader, digest, again, frame = item
        if not again and not (frame and self.unpacks_to(frame, shader)):
            frame = self.coder.pack(shader)
        return key, graphics_scratch([shader]), digest, frame

    def unpacks_to(self, frame, shader):
        try:
            return self.coder.unpack(frame) == shader
        except ValueError:
            return False

    def entries(self, shaders):
        """shaders: a list, or anything that has a length and gives (key,
        bytes) by number."""
        if not self.coder:
            self.coder = small.Coder(small.choose_shared(
                [size_of(shaders, n) for n in range(len(shaders))], lambda n: shaders[n][1]))
        started = set()

        def work():
            for n in range(len(shaders)):
                key, shader = shaders[n]
                digest = small.same_bytes(shader)
                again = digest in started
                started.add(digest)
                frame = None
                if not again and key in self.old:
                    frame = self.reader.stored(*self.old[key])
                yield key, shader, digest, again, frame

        rows = []
        for key, scratch, digest, frame in small.in_threads(self.packed, work()):
            if digest not in self.spool:
                self.spool.add(digest, frame)
            rows.append((key, scratch, digest))
            if len(rows) % 1000 == 0:
                print("o2n_shpack: packed %d of %d" % (len(rows), len(shaders)), flush=True)
        stored = dict(self.spool.items())
        return [Entry(key, scratch, stored[digest]) for key, scratch, digest in rows]


def size_of(shaders, n):
    return shaders.size(n) if hasattr(shaders, "size") else len(shaders[n][1])


def is_small(pack):
    try:
        with open(pack, "rb") as f:
            return f.read(len(small.MAGIC)) == small.MAGIC
    except OSError:
        return False


def write_pack_file(path, shaders):
    """Writes [(key, bytes)], sorted by key, as one plain file; its size."""
    size, new = prepare_pack_file(path, Plain.entries(shaders))
    if new:
        put_in_place(fresh(path), path)
    return size


def prepare_pack_file(path, entries, shared=None):
    """Writes sorted entries as fresh(path), a small pack if there are shared
    words: (its size, whether it has to take the place of what is there)."""
    at = PACK_HEAD.size + PLACE.size * len(entries)
    head, body = b"", []
    if shared is not None:
        at += small.SHARED_PLACE.size
        head = small.SHARED_PLACE.pack(at, len(shared))
        body.append(shared)
        at += len(shared)
    places, there = [], {}
    for entry in entries:
        place = there.get(id(entry.stored)) if shared is not None else None
        if place is None:
            gap = -at % 8 if shared is None else 0
            body += [bytes(gap), entry.stored]
            place = there[id(entry.stored)] = at + gap
            at += gap + len(entry.stored)
        places.append((int(entry.key, 16), place, len(entry.stored)))
    if at >> 32:   # neither FAT32 nor the 32-bit places take more
        raise BadPack("%s would reach 4 GiB: use a smaller --part-mib" % path)
    scratch = SCRATCH_KNOWN | max((entry.scratch for entry in entries), default=0)
    magic = PACK_MAGIC if shared is None else small.MAGIC
    pieces = [PACK_HEAD.pack(magic, len(entries), scratch), head]
    pieces += [PLACE.pack(*place) for place in places] + body
    new = not holds(path, pieces, at)
    if new:
        write_fresh(path, pieces)
    return at, new


def split(entries, limit, first=0):
    """Cuts the sorted entries into lists that each fit in a file of `limit`,
    `first` bytes of which are taken."""
    files, used = [[]], PACK_HEAD.size + first
    for entry in entries:
        need = PLACE.size + len(entry.stored) + 8   # 8: the most a gap takes
        if files[-1] and used + need > limit:
            files.append([])
            used = PACK_HEAD.size + first
        files[-1].append(entry)
        used += need
    return files


class Spool:
    """The shaders of a pack until it is written: in a file beside it that is
    gone at the end, as all of them take gigabytes and not every computer has
    the memory. Where the drive has no room for that they stay in memory."""

    ROOM = 12 << 30   # this file, the new pack and what else is under way

    def __init__(self, folder):
        room = shutil.disk_usage(folder or ".").free >= self.ROOM
        self.file = tempfile.TemporaryFile(dir=folder or ".") if room else None
        self.at, self.found = 0, {}

    def __contains__(self, key):
        return key in self.found

    def __len__(self):
        return len(self.found)

    def add(self, key, shader):
        if self.file:
            self.file.write(shader)
            self.found[key] = slice(self.at, self.at + len(shader))
            self.at += len(shader)
        else:
            self.found[key] = shader

    def items(self):
        """(key, bytes) of each, as added. Nothing can be added any more."""
        whole = None
        if self.file and self.at:
            self.file.flush()
            whole = memoryview(mmap.mmap(self.file.fileno(), 0, access=mmap.ACCESS_READ))
        for key, found in self.found.items():
            yield key, whole[found] if whole else found

    def sorted(self):
        """[(key, bytes)], by number."""
        return sorted(self.items(), key=lambda item: int(item[0], 16))

    def close(self):
        if self.file:
            self.file.close()


# ---- whole packs ----

def write_whole(out, shaders, limit, form=Plain):
    """Writes the pack's files and removes those of a longer pack; the size.
    They change places together, once all are written: files of two packs, cut
    at different shaders, would lack some."""
    entries = form.entries(shaders)
    files, total = split(entries, limit, len(form.shared or b"")), 0
    if len(files) > MOST_FILES:
        raise BadPack("%d parts needed; the runtime reads at most %d" % (len(files), MOST_FILES))
    ready = []
    try:
        for number, part in enumerate(files):
            path = pack_file(out, number)
            size, new = prepare_pack_file(path, part, form.shared)
            total += size
            if new:
                ready.append(path)
            if len(files) > 1:
                print("%s: part %d, %d shaders, %.1f MiB" % (path, number, len(part), mib(size)))
    except BaseException:
        for path in ready:
            os.remove(fresh(path))
        raise
    if form is not Plain:
        form.close()    # Windows replaces no file that is open
    for path in reversed(ready):    # the first last: it says which form the pack has
        put_in_place(fresh(path), path)
    remove_longer(out, len(files))
    return total


def remove_longer(pack, count):
    """Removes the parts of a longer pack that was there before one of `count`:
    the last first, as what is behind a gap would not be found again."""
    for number in reversed(range(count, MOST_FILES)):
        if os.path.exists(pack_file(pack, number)):
            remove_patiently(pack_file(pack, number))


def left_over(pack):
    """Whether a pack of the small form still has plain parts beside it: the
    last conversion was cut before it had removed them."""
    return is_small(pack) and any(not is_small(path) for path in pack_files(pack))


class PackInPlace:
    """The shaders of a finished pack by number, read when they are needed."""

    def __init__(self, pack):
        self.parts = [PackReader(path) for path in pack_files(pack)]
        found = {}
        for part in self.parts:
            for key, at, size in part.places:
                found.setdefault(key, (part, at, size))
        self.rows = sorted(found.items(), key=lambda row: int(row[0], 16))

    def __len__(self):
        return len(self.rows)

    def __getitem__(self, n):
        key, (part, at, size) = self.rows[n]
        return key, part.shader(at, size)

    def size(self, n):
        return self.rows[n][1][2]

    def close(self):
        for part in self.parts:
            part.close()


def convert(pack, to_small, limit=3584 << 20):
    """Writes a finished pack again in the other form. All its shaders stay as
    they are, and so do its fix pack and the note on its uam."""
    if not os.path.isfile(pack):
        raise BadPack("%s: no such pack" % pack)
    if to_small and left_over(pack):
        remove_longer(pack, sum(map(is_small, pack_files(pack))))
        print("%s: removed the parts of the pack before" % pack)
        return
    if is_small(pack) == to_small:
        print("%s: nothing to do, it has that form" % pack)
        return
    if to_small and not small.zstd:
        raise BadPack("a small pack takes Python 3.14, or the backports.zstd package")
    before = sum(map(os.path.getsize, pack_files(pack)))
    shaders = PackInPlace(pack)
    spool = Spool(os.path.dirname(pack))
    form = Converted(shaders, spool, to_small)
    try:
        size = write_whole(pack, shaders, limit, form)
    finally:
        form.close()
    print("%s: %d shaders, %.1f MiB before and %.1f MiB now" % (
        pack, len(shaders), mib(before), mib(size)))


class Converted(Small):
    """Either form, for a pack that is read from where it will be written."""

    def __init__(self, shaders, spool, to_small):
        super().__init__(spool)
        self.shaders, self.to_small = shaders, to_small

    @property
    def shared(self):
        return self.coder.shared if self.to_small else None

    def entries(self, shaders):
        if self.to_small:
            return super().entries(shaders)
        needs = {}
        for n in range(len(shaders)):
            key, shader = shaders[n]
            self.spool.add(key, shader)
            needs[key] = graphics_scratch([shader])
        return [Entry(key, needs[key], shader) for key, shader in self.spool.items()]

    def close(self):
        self.shaders.close()
        super().close()
