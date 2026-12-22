# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What the game was seen to bind (logs/shader-images.txt): the formats of
loaded images and the pitch-linear textures, and the jobs they change."""
import collections
import os
import re

from o2n_shb_files import put_text, read_glsl, read_json
from o2n_shb_jobs import KEY

# A translator format name is a channel layout and a component type; its GLSL
# qualifier follows from the two. NVN numbers each layout's types in one run
# (src/common/nvn_fmt.c has the codes).
NORM_INT = ("Unorm", "Snorm", "Uint", "Sint")
ALL_TYPES = ("Float",) + NORM_INT
WIDE = ("Float", "Uint", "Sint")
RUNS = (  # first NVN code, layout, qualifier stem, types in order
    (0x01, "R8", "r8", NORM_INT),
    (0x05, "R16", "r16", ALL_TYPES),
    (0x0A, "R32", "r32", WIDE),
    (0x0D, "R8G8", "rg8", NORM_INT),
    (0x11, "R16G16", "rg16", ALL_TYPES),
    (0x16, "R32G32", "rg32", WIDE),
    (0x25, "R8G8B8A8", "rgba8", NORM_INT),
    (0x29, "R16G16B16A16", "rgba16", ALL_TYPES),
    (0x2E, "R32G32B32A32", "rgba32", WIDE),
)
SUFFIX = {"Float": "f", "Unorm": "", "Snorm": "_snorm", "Uint": "ui", "Sint": "i"}


def format_tables():
    """(NVN code to translator name, translator name to GLSL qualifier)."""
    names, qualifiers = {}, {}
    for first, layout, stem, types in RUNS:
        for code, kind in enumerate(types, first):
            names[code] = layout + kind
            qualifiers[layout + kind] = stem + SUFFIX[kind]
    # sRGB RGBA8 loads the raw texels; the packed formats stand alone.
    names[0x38] = "R8G8B8A8Unorm"
    for code, name, qualifier in ((0x3D, "R10G10B10A2Unorm", "rgb10_a2"),
                                  (0x3E, "R10G10B10A2Uint", "rgb10_a2ui"),
                                  (0x3F, "R11G11B10Float", "r11f_g11f_b10f")):
        names[code] = name
        qualifiers[name] = qualifier
    return names, qualifiers


NVN_FMT, GLSL_FMT = format_tables()


def image_lines(path):
    """The usable lines of one log, in one spelling: "<key> t<binding> pitch"
    and "<key> <slot> 0x<format> <texel buffer>". Others are passed over."""
    found = set()
    with open(path) as stream:
        for fields in map(str.split, stream):
            if len(fields) < 3 or not KEY.fullmatch(fields[0]):
                continue
            key, where, what = fields[:3]
            try:
                if len(fields) == 3 and where.startswith("t") and what == "pitch":
                    found.add("%s t%d pitch" % (key, int(where[1:])))
                else:
                    buffer = fields[3] if len(fields) > 3 else "0"
                    found.add("%s %d 0x%x %s" % (key, int(where), int(what, 16), buffer))
            except ValueError:
                pass
    return found


def known_images(opts, rows):
    """All lines ever seen for this extraction's shaders. The --images logs
    add to <extract>/shader-images.txt, which later builds read without them;
    lines of other games in a shared log are left out. Returns (sorted lines,
    count of new ones)."""
    store = os.path.join(opts.extract, "shader-images.txt")
    kept = image_lines(store) if os.path.exists(store) else set()
    offered = set().union(*(image_lines(p) for p in opts.images))
    added = {line for line in offered - kept if line.split()[0] in rows}
    every = sorted(kept | added)
    if added:
        put_text(store, "".join(line + "\n" for line in every))
    return every, len(added)


def declaration(source, handle):
    """(qualifier, name) of the image uniform the translator made for a
    handle, only if the shader loads from it or does atomics on it (stores
    convert by the descriptor's format)."""
    found = re.search(r"layout \(binding = \d+(?:, (\w+))?\) uniform \w*image\w+ (\w*_i_tcb_%X_\w*);"
                      % handle, source)
    if found is None:
        return None
    read = r"image(?:Load|Atomic\w*)\(%s\b" % re.escape(found.group(2))
    return found.groups() if re.search(read, source) else None


def image_formats(opts, jobs):
    """Sets "image_formats" on jobs that load an image declared with another
    format than the game binds. Image slot r is translator handle 72 + 2r.
    Returns (jobs to translate again, notes for the summary)."""
    bound = collections.defaultdict(set)
    for fields in map(str.split, opts.image_lines):
        if fields[2] != "pitch":
            bound[fields[0], int(fields[1])].add(int(fields[2], 16))
    by_key = {job["key"]: job for job in jobs}
    changed, notes = {}, []
    for key, slot in sorted(bound):
        job = by_key.get(key)
        data = read_glsl(opts, key) if job else None
        if data is None:
            continue
        handle = 72 + 2 * slot
        found = declaration(data.decode(errors="replace"), handle)
        if found is None:
            continue
        declared = found[0]
        codes = bound[key, slot]
        names = {NVN_FMT.get(code) for code in codes}
        where = "%s image slot %d" % (key, slot)
        if None in names:
            notes.append("%s: NVN format(s) %s have no translator format" % (
                where, ", ".join(map(hex, sorted(codes)))))
        elif len(names) > 1:
            notes.append("%s: bound with %d formats (%s); one module cannot "
                         "load all of them" % (where, len(names), ", ".join(sorted(names))))
        else:
            (name,) = names
            if GLSL_FMT.get(name) == declared:
                continue
            wanted = job.setdefault("image_formats", {})
            if wanted.get(str(handle)) != name:
                wanted[str(handle)] = name
                changed[key] = job
                notes.append("%s: declared %s, bound %s" % (where, declared, name))
    return list(changed.values()), notes


def layer_clamps(opts, jobs):
    """A pitch-linear texture has one layer. Switch 2 hardware clamps the layer
    of an array sample, Switch 1 reads beyond it, so shaders sampling such a
    binding as an array get those handles in "layer_clamp". Returns the jobs
    that changed."""
    by_key = {job["key"]: job for job in jobs}
    pitch = collections.defaultdict(set)
    for fields in map(str.split, opts.image_lines):
        if fields[2] == "pitch" and fields[0] in by_key:
            pitch[fields[0]].add(int(fields[1][1:]))
    changed = []
    for key in sorted(pitch):
        made = read_json(os.path.join(opts.work, "glsl", key + ".json")) or {}
        handles = set()
        for texture in made.get("textures", []):
            if (texture.get("binding") in pitch[key] and "Array" in texture.get("type", "")
                    and texture.get("cbuf_slot", -1) < 0):
                handles.add(texture["handle"])
        job = by_key[key]
        if handles and job.get("layer_clamp") != sorted(handles):
            job["layer_clamp"] = sorted(handles)
            changed.append(job)
    return changed
