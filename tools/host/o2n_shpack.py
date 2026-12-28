#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Puts translated shaders together into the shader pack the console loads.

usage: o2n_shpack.py [--part-mib N] [--base PACK | --fix-pack] <out.pack> <work dir> [...]
       o2n_shpack.py --sbuf-table <out.sbuf> <pack> <work dir> [...]

A <work dir> is one of tools/shaders/o2n_shbuild.py: its store has uam's modules
and the translator's bindings that belong to them. The same shader may be in
several: the first with a usable module counts, so newer results are named
first. Of one with a pick.txt only the shaders listed there are taken.

  --part-mib N   largest size of one pack file (3584 unless given; FAT32 and
                 the format's offsets end at 4 GiB). A larger pack goes on in
                 <name>.1.pack, <name>.2.pack, ...
  --base PACK    takes the shaders no work dir has from this pack
  --fix-pack     leaves the pack as it is and writes only what is different to
                 shaders.fix.pack beside it, which the console searches first.
                 That is one small file to copy. The whole pack is written
                 instead when a small one cannot do it (the reason is printed).
  --sbuf-table   for packs from before storage buffers had the game's slots:
                 writes the list of corrections the console applies

Writing a whole pack removes the shaders.fix.pack beside it, and any writing
removes shaders.uam.json, the note on which uam made the pack: only
o2n_shbuild.py knows that and writes it afterwards.

include/o2n/nvn_pack.h describes the files. A pack is made from a game's
shaders: it is game data and stays out of the source tree.
"""
import contextlib
import json
import mmap
import os
import shutil
import struct
import sys
import tempfile
from collections import Counter, namedtuple

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                                "shaders"))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from o2n_place import put_in_place  # noqa: E402
from o2n_shb_store import MODULE, NOTE, PICK_NAME, Store  # noqa: E402

# ---- the numbers of include/o2n/nvn_pack.h ----

PACK_MAGIC, TABLE_MAGIC = b"O2NSHPK1", b"O2NSBUF1"
FIX_NAME = "shaders.fix.pack"
RECORD_NAME = "shaders.uam.json"    # o2n_shbuild.py UAM_RECORD
MOST_FILES = 8
PACK_HEAD = struct.Struct("<8sII")  # magic, shaders, scratch word
PLACE = struct.Struct("<QII")       # key, offset, size
SHADER_HEAD = struct.Struct("<7Bx")  # stage, four pair counts, flags, bank 2 records
BANK2_RECORD = struct.Struct("<BBHH")
SCRATCH_KNOWN = 1 << 31             # in the scratch word: it was filled in
GS_PASSTHROUGH = 1

BINDINGS = 16           # uniform and storage bindings, and storage slots
TEXTURES, IMAGES = 32, 8
FROM_IMAGE = 0x80       # a texture that reads image slot n: 0x80 + n
FROM_UNIFORM = 0x40     # a storage buffer that is uniform buffer n: 0x40 + n
TRANSLATOR_BUFFER = 0x80  # the translator's own buffers: pool table, log, window
LEAVE_UNBOUND = 0xFF

# The hardware's constant banks: the driver's, the shader's constants, the
# texture handles, then the game's 16 uniform buffers; 24 is NVN2's push data.
UNIFORM_BANKS = frozenset(range(3 + 16)) | {24}
TRANSLATOR_BANK = 255

# Handle words in the driver's bank (bytes), 8 bytes for each slot.
TEXTURE_WORDS, IMAGE_WORDS = 0x20, 0x120
# The handle bank: ends here; how a handle is made from its words.
HANDLE_BANK, HANDLE_BANK_END = 2, 0x968
ONE_WORD, FIXED_SAMPLER = 0, 3
WHOLE_POOL = 4096       # an array this long is the game's pool of all textures

# Of each stage: its number in the pack, and the word of the driver's bank
# where its storage buffers begin (four words each).
Stage = namedtuple("Stage", "number storage")
STAGES = {name: Stage(number, 68 + 64 * (number if name != "cs" else 2))
          for number, name in enumerate(("vs", "hs", "ds", "gs", "ps", "cs"))}
COMPUTE = STAGES["cs"].number
# Compute shaders of the Switch 2 find their uniform buffers from this word on.
COMPUTE_UNIFORMS = 132

# ---- the numbers of src/runtime/nvn_dk.c ----

# Scratch memory for each warp: the first queue gets what the pack's graphics
# shaders need, within these limits; compute may use a queue with more.
QUEUE_LEAST, QUEUE_MOST, COMPUTE_MOST = 0x2000, 0x20000, 0x100000
SCRATCH_STEP = 0x200

DKSH_MAGIC = 0x48534B44
DKSH_HEAD = struct.Struct("<6I")    # magic, head, control, code sizes, programs' place, count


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


# ---- from the translator's bindings to the pack's ----

def slot_at(word, table, count):
    """Which slot's handle a word of the driver's bank is, or None."""
    slot, odd = divmod(4 * word - table, 8)
    return slot if not odd and 0 <= slot < count else None


def handle_words(texture):
    """(kind, byte of the texture's word, byte of the sampler's word or its
    number) for a texture whose handle comes from the handle bank, or None.
    The translator packs two word numbers of 14 bits and the kind into
    "handle", and the two banks into "cbuf_slot" (negative: the usual one)."""
    packed, banks = texture["handle"] & 0xFFFFFFFF, texture.get("cbuf_slot", -1)
    kind = packed >> 28
    first, second = 4 * (packed & 0x3FFF), packed >> 14 & 0x3FFF
    first_bank = second_bank = HANDLE_BANK
    if banks >= 0:
        first_bank = banks & 0xFFFF
        second_bank = (banks >> 16) - 1 if banks >> 16 else first_bank
    last = HANDLE_BANK_END - 4
    if kind > FIXED_SAMPLER or first_bank != HANDLE_BANK or first > last:
        return None
    if kind == ONE_WORD:
        return kind, first, 0
    if kind == FIXED_SAMPLER:
        return kind, first, second
    second *= 4
    return (kind, first, second) if second_bank == HANDLE_BANK and second <= last else None


def storage_slot(stage, buffer):
    """The number the pack has for a storage buffer, or None. The translator
    counts a shader's buffers as it meets them; the game's slot follows from
    where in the driver's bank the buffer's address was read."""
    bank, word = buffer.get("cb_slot", -1), buffer.get("cb_offset", -1)
    if bank == TRANSLATOR_BANK and 0 <= word <= 3:
        return TRANSLATOR_BUFFER + word
    if bank != 0:
        return None
    first, count, mark = STAGES[stage].storage, BINDINGS, 0
    if stage == "cs" and COMPUTE_UNIFORMS <= word < first:
        first, mark = COMPUTE_UNIFORMS, FROM_UNIFORM
    slot, odd = divmod(word - first, 4)
    return mark | slot if not odd and 0 <= slot < count else None


class Bindings:
    """What one shader binds, as the pack says it. `bindless` and `dropped`
    count what the console does not bind."""

    def __init__(self, resources):
        self.stage = resources["stage"]
        self.passthrough = bool(resources.get("gs_passthrough"))
        self.uniform, self.texture, self.image, self.storage = [], [], [], []
        self.bank2 = []
        self.bindless = self.dropped = 0
        for item in resources.get("cbufs", []):
            self.buffer(self.uniform, item, item.get("slot", -1), UNIFORM_BANKS)
        for item in resources.get("sbufs", []):
            self.buffer(self.storage, item, storage_slot(self.stage, item))
        for item in resources.get("textures", []):
            if item.get("array", 1) < WHOLE_POOL:   # the pools are always bound
                self.add_texture(item)
        for item in resources.get("images", []):
            self.add_image(item)

    def buffer(self, pairs, item, number, allowed=None):
        good = number is not None if allowed is None else number in allowed
        if good and 0 <= item.get("binding", -1) < BINDINGS:
            pairs.append((item["binding"], number))
        else:
            self.dropped += 1

    def miss(self, item):
        if item.get("cbuf_slot", -1) >= 0:
            self.bindless += 1
        else:
            self.dropped += 1

    def add_texture(self, item):
        first, length = item["binding"], max(1, item.get("array", 1))
        slot = image = None
        if item.get("cbuf_slot", -1) < 0:
            slot = slot_at(item["handle"], TEXTURE_WORDS, TEXTURES)
            image = slot_at(item["handle"], IMAGE_WORDS, IMAGES)
        if slot is not None:
            room = min(TEXTURES - first, TEXTURES - slot, length)
            self.texture += [(first + n, slot + n) for n in range(room)]
            self.dropped += length - max(room, 0)
            return
        if image is not None and length == 1 and first < TEXTURES:
            self.texture.append((first, FROM_IMAGE | image))
            return
        words = handle_words(item)
        if not words or (length > 1 and words[0] != ONE_WORD):
            self.miss(item)
            return
        kind, word, sampler = words
        for n in range(length):
            if first + n < TEXTURES and word + 8 * n <= HANDLE_BANK_END - 4:
                self.bank2.append((first + n, kind, word + 8 * n, sampler))
            else:
                self.dropped += 1

    def add_image(self, item):
        slot = None
        if item.get("cbuf_slot", -1) < 0:
            slot = slot_at(item["handle"], IMAGE_WORDS, IMAGES)
        if slot is None or item["binding"] >= IMAGES:
            self.miss(item)
        else:
            self.image.append((item["binding"], slot))

    def packed(self):
        """The bytes in front of the module."""
        groups = (self.uniform, self.texture, self.image, self.storage)
        out = bytearray(SHADER_HEAD.pack(STAGES[self.stage].number, *map(len, groups),
                                         GS_PASSTHROUGH if self.passthrough else 0,
                                         len(self.bank2)))
        for group in groups:
            for pair in group:
                out += bytes(pair)
        for record in self.bank2:
            out += BANK2_RECORD.pack(*record)
        return bytes(out) + bytes(-len(out) % 8)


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


def queue_scratch(need):
    """What the console's first queue gets for a pack that needs `need`."""
    return max(QUEUE_LEAST, min(QUEUE_MOST, need + -need % SCRATCH_STEP))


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
    """One open pack file: its scratch word and its shaders' places."""

    def __init__(self, path):
        self.path = path
        self.file = open(path, "rb")
        try:
            head = self.file.read(PACK_HEAD.size)
            if len(head) < PACK_HEAD.size or not head.startswith(PACK_MAGIC):
                raise NotAPack(path)
            _magic, count, self.scratch = PACK_HEAD.unpack(head)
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
        self.file.close()

    def read(self, at, size):
        self.file.seek(at)
        return self.file.read(size)


def each_shader(pack):
    """(key, its bytes) of a whole pack, one at a time."""
    found = set()
    for path in pack_files(pack):
        with PackReader(path) as part:
            for key, at, size in part.places:
                shader = part.read(at, size)
                if len(shader) != size:
                    raise BadPack("%s: cut short" % path)
                if key not in found:
                    found.add(key)
                    yield key, shader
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


def write_pack_file(path, shaders):
    """Writes [(key, bytes)], sorted by key, as one file; its size."""
    size, new = prepare_pack_file(path, shaders)
    if new:
        put_in_place(fresh(path), path)
    return size


def prepare_pack_file(path, shaders):
    """The same up to the last step: (its size, whether fresh(path) has to take
    the place of what is there)."""
    places, body = [], []
    at = PACK_HEAD.size + PLACE.size * len(shaders)
    for key, shader in shaders:
        gap = -at % 8
        body += [bytes(gap), shader]
        places.append((int(key, 16), at + gap, len(shader)))
        at += gap + len(shader)
    if at >> 32:   # neither FAT32 nor the 32-bit places take more
        raise BadPack("%s would reach 4 GiB: use a smaller --part-mib" % path)
    scratch = SCRATCH_KNOWN | graphics_scratch(shader for _key, shader in shaders)
    pieces = [PACK_HEAD.pack(PACK_MAGIC, len(shaders), scratch)]
    pieces += [PLACE.pack(*place) for place in places] + body
    new = not holds(path, pieces, at)
    if new:
        write_fresh(path, pieces)
    return at, new


def split(shaders, limit):
    """Cuts the sorted shaders into lists that each fit in a file of `limit`."""
    files, used = [[]], PACK_HEAD.size
    for shader in shaders:
        need = PLACE.size + len(shader[1]) + 8   # 8: the most a gap takes
        if files[-1] and used + need > limit:
            files.append([])
            used = PACK_HEAD.size
        files[-1].append(shader)
        used += need
    return files


def remove_fix(pack, reason):
    path = beside(pack, FIX_NAME)
    if os.path.exists(path):
        os.remove(path)
        print("%s removed: %s" % (path, reason))


# ---- the fix pack ----

class NeedsWhole(Exception):
    """Why a fix pack cannot do it."""


def stored_size(shaders):
    return sum(len(shader) + PLACE.size + 8 for _key, shader in shaders)


def changed_shaders(pack, shaders, limit):
    """Those of the sorted shaders that the pack does not hold just so. Raises
    NeedsWhole. The pack is read shader by shader, never held in memory."""
    now, same, needs = dict(shaders), set(), []
    try:
        for path in pack_files(pack):
            with PackReader(path) as part:
                if not part.scratch & SCRATCH_KNOWN:
                    raise NeedsWhole("the pack there was written before its scratch was recorded")
                needs.append(part.scratch ^ SCRATCH_KNOWN)
                for key, at, size in part.places:
                    if key not in now:
                        raise NeedsWhole("a shader in the pack is no longer built (%s)" % key)
                    if size == len(now[key]) and part.read(at, size) == now[key]:
                        same.add(key)
    except NotAPack as e:
        raise NeedsWhole("%s is not a shader pack" % e.args[0]) from None
    except (OSError, ValueError) as e:
        raise NeedsWhole("the pack there cannot be read (%s)" % e) from None
    if not needs:
        raise NeedsWhole("no pack there")
    changed = [item for item in shaders if item[0] not in same]
    size, total = stored_size(changed), stored_size(shaders)
    if 4 * size > total:
        raise NeedsWhole("%d of %d shaders changed, %.1f of %.1f MiB: more than a quarter of "
                         "the pack" % (len(changed), len(shaders), mib(size), mib(total)))
    needs.append(graphics_scratch(shader for _key, shader in changed))
    if queue_scratch(max(needs)) != queue_scratch(graphics_scratch(now.values())):
        raise NeedsWhole("the first queue's scratch would differ from a whole pack's")
    if PACK_HEAD.size + size > limit:
        raise NeedsWhole("the changes do not fit in one file")
    return changed


def write_fix(pack, shaders, changed):
    if not changed:
        print("%s: all %d shaders as they are in the pack" % (pack, len(shaders)))
        remove_fix(pack, "no shader differs from the pack's")
        return False
    path = beside(pack, FIX_NAME)
    size = write_pack_file(path, changed)
    print("%s: %d of %d shaders differ from %s (%.1f MiB); its parts are left as they are" % (
        path, len(changed), len(shaders), pack, mib(size)))
    return True


# ---- old packs: which shaders have constants ----

def has_constants(part, at, size):
    """Whether the module of a pack's shader has constant data (its program's
    second constant bank is not empty). Most times its first KiB tells."""
    for length in (min(size, 1024), size):
        shader = part.read(at, length)
        word = program_word(shader[module_place(shader):], 16)
        if word is not None:
            return word != 0
    return False


def old_dfdy_count(pack):
    """How many shaders that the console would load from this pack and its fix
    pack have constant data. Before a repair (tools/shaders/uam/changes.json,
    e015ad728c5b1a80) uam left 16 such bytes in each shader that uses dFdy;
    since then no shader has any. So in a pack without shaders.uam.json these
    are the ones to build again."""
    constants = {}
    for source in (beside(pack, FIX_NAME), pack):   # the console's order: first one counts
        for path in pack_files(source):
            with PackReader(path) as part:
                for key, at, size in part.places:
                    if key not in constants:
                        constants[key] = has_constants(part, at, size)
    return sum(constants.values())


# ---- --sbuf-table ----

def in_range(number):
    return number is not None and 0 <= number < BINDINGS


def correction(key, stage, pairs, stores):
    """The sorted (binding, slot) pairs a shader of an old pack should have,
    from the first bindings whose own numbers are the pack's; None when
    there are none."""
    for store in stores:
        note = store.get(key, NOTE)
        if note is None:
            continue
        buffers = json.loads(note).get("sbufs", [])
        buffers = [b for b in buffers if in_range(b.get("binding")) and in_range(b.get("slot"))]
        if sorted((b["binding"], b["slot"]) for b in buffers) == pairs:
            slots = [(b["binding"], storage_slot(stage, b)) for b in buffers]
            return sorted((b, LEAVE_UNBOUND if s is None else s) for b, s in slots)
    return None


def write_sbuf_table(out, pack, folders):
    names = {stage.number: name for name, stage in STAGES.items()}
    rows, right, unknown = [], 0, 0
    stores = [Store(folder) for folder in folders]
    for path in pack_files(pack):
        with PackReader(path) as part:
            for key, at, _size in part.places:
                stage, cb, tx, im, sb, _flags, _bank2 = SHADER_HEAD.unpack(
                    part.read(at, SHADER_HEAD.size))
                if not sb:
                    continue
                raw = part.read(at + SHADER_HEAD.size + 2 * (cb + tx + im), 2 * sb)
                pairs = sorted(zip(raw[::2], raw[1::2]))
                want = correction(key, names[stage], pairs, stores)
                if want is None:
                    unknown += 1
                elif want == pairs:
                    right += 1
                else:
                    rows.append((int(key, 16), want))
    for store in stores:
        store.close()
    table = [PACK_HEAD.pack(TABLE_MAGIC, len(rows), 0)]
    for key, pairs in sorted(rows):
        flat = bytes(number for pair in pairs for number in pair)
        table.append(struct.pack("<QB7x32s", key, len(pairs), flat))
    replace_file(out, table)
    print("%s: %d correction(s); %d entr(ies) already right, %d without matching "
          "bindings" % (out, len(rows), right, unknown))


# ---- the command line ----

def picked_keys(folder, keys):
    """Those of the keys that the folder's pick.txt lists, all without one."""
    try:
        with open(os.path.join(folder, PICK_NAME)) as f:
            chosen = set(f.read().split())
    except FileNotFoundError:
        return keys
    return [key for key in keys if key in chosen]


def read_inputs(folders):
    """(key, resources, module) of the work folders' shaders, one at a time:
    all of them take gigabytes. Of a key the first usable one."""
    found = set()
    for folder in folders:
        with Store(folder) as store:
            noted = set(store.keys(NOTE))
            for key in picked_keys(folder, store.keys(MODULE)):
                if key in found or key not in noted:
                    continue
                module = store.get(key, MODULE)
                if valid_dksh(module):
                    found.add(key)
                    yield key, json.loads(store.get(key, NOTE)), module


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

    def sorted(self):
        """[(key, bytes)]. Nothing can be added any more."""
        whole = None
        if self.file and self.at:
            self.file.flush()
            whole = memoryview(mmap.mmap(self.file.fileno(), 0, access=mmap.ACCESS_READ))
        keys = sorted(self.found, key=lambda key: int(key, 16))
        return [(key, whole[self.found[key]] if whole else self.found[key]) for key in keys]


class Report:
    """What is told about the shaders of a pack."""

    def __init__(self, shaders, bindless, dropped):
        self.bindless, self.dropped = bindless, dropped
        names = {stage.number: name for name, stage in STAGES.items()}
        self.stages = Counter(names.get(shader[0], "?") for _key, shader in shaders)
        self.queue = queue_scratch(graphics_scratch(shader for _key, shader in shaders))
        self.largest, self.big, self.refused = (-1, ""), [], []
        for key, shader in shaders:
            need = shader_scratch(shader)
            self.largest = max(self.largest, (need, key))
            if need > self.queue:
                fits = shader[0] == COMPUTE and need <= COMPUTE_MOST
                (self.big if fits else self.refused).append(key)

    def print_refused(self):
        if self.refused:
            print("%d shader(s) need more scratch than the runtime allows: refused at load (%s)"
                  % (len(self.refused), " ".join(self.refused)))

    def print_whole(self, out, size, kept, base):
        count = sum(self.stages.values())
        stages = ", ".join("%s %d" % item for item in sorted(self.stages.items()))
        print("%s: %d shaders (%s), %.1f MiB; %d bindless texture/image binding(s) not bound" %
              (out, count, stages, mib(size), self.bindless))
        if kept:
            print("%d shader(s) kept from %s, %d from the inputs" % (kept, base, count - kept))
        if self.dropped:
            print("%d binding(s) outside the runtime's slot ranges were dropped" % self.dropped)
        print("largest scratch per warp: 0x%x (%s)" % self.largest)
        print("the first queue gets 0x%x of scratch per warp, %.0f MiB in all" % (
            self.queue, mib(256 * self.queue)))
        if self.big:
            print("%d compute shader(s) need more than those 0x%x: the runtime runs them on "
                  "its big-scratch queue (%s)" % (len(self.big), self.queue, " ".join(self.big)))
        self.print_refused()


def write_whole(out, shaders, limit):
    """Writes the pack's files and removes those of a longer pack; the size.
    They change places together, once all are written: files of two packs, cut
    at different shaders, would lack some."""
    files, total = split(shaders, limit), 0
    if len(files) > MOST_FILES:
        sys.exit("%d parts needed; the runtime reads at most %d" % (len(files), MOST_FILES))
    ready = []
    try:
        for number, part in enumerate(files):
            path = pack_file(out, number)
            size, new = prepare_pack_file(path, part)
            total += size
            if new:
                ready.append(path)
            if len(files) > 1:
                print("%s: part %d, %d shaders, %.1f MiB" % (path, number, len(part), mib(size)))
    except BaseException:
        for path in ready:
            os.remove(fresh(path))
        raise
    for path in ready:
        put_in_place(fresh(path), path)
    for number in range(len(files), MOST_FILES):
        if os.path.exists(pack_file(out, number)):
            os.remove(pack_file(out, number))
    return total


def make_pack(out, folders, limit, base, fix):
    built = Spool(os.path.dirname(out))
    bindless = dropped = 0
    for key, resources, module in read_inputs(folders):
        bindings = Bindings(resources)
        bindless += bindings.bindless
        dropped += bindings.dropped
        built.add(key, bindings.packed() + module)
    kept = 0
    if base:
        for key, shader in each_shader(base):
            if key not in built:
                built.add(key, shader)
                kept += 1
    if not len(built):
        sys.exit("nothing to pack: no usable shader in %s" % ", ".join(folders))
    shaders = built.sorted()
    report = Report(shaders, bindless, dropped)

    is_fix = os.path.basename(out) == FIX_NAME   # asked for by name: a pack like any other
    if not is_fix and os.path.exists(beside(out, RECORD_NAME)):
        os.remove(beside(out, RECORD_NAME))
    if fix and not is_fix and os.path.exists(out):
        try:
            if write_fix(out, shaders, changed_shaders(out, shaders, limit)):
                report.print_refused()
            return
        except NeedsWhole as reason:
            print("%s: the whole pack is written: %s" % (out, reason))
    size = write_whole(out, shaders, limit)
    if not is_fix:
        remove_fix(out, "the whole pack has its shaders")
    report.print_whole(out, size, kept, base)


def pack_order(args):
    """What the command line asks of make_pack, as its arguments."""
    limit, base, fix = 3584, None, False
    while args and args[0].startswith("--"):
        option = args.pop(0)
        if option == "--fix-pack":
            fix = True
        elif option in ("--part-mib", "--base") and args:
            value = args.pop(0)
            if option == "--base":
                base = value
            else:
                limit = int(value)
        else:
            sys.exit(__doc__)
    if len(args) < 2 or limit <= 0 or (base and fix):
        sys.exit(__doc__)
    return args[0], args[1:], limit << 20, base, fix


def main(args):
    try:
        if len(args) > 3 and args[0] == "--sbuf-table":
            write_sbuf_table(args[1], args[2], args[3:])
        else:
            make_pack(*pack_order(args))
    except BadPack as why:
        sys.exit(str(why))


if __name__ == "__main__":
    main(sys.argv[1:])
