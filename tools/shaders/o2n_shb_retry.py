# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The two failures a second translation can cure: textureSize on a texture
that is really 3D, and more storage buffers than can be bound."""
import re

from o2n_shb_compile import compile_all
from o2n_shb_files import read_glsl, read_note
from o2n_shb_jobs import save_jobs
from o2n_shb_translate import translate

# A size query on a texture of the bank with the handles; the name has the handle in hex.
TXQ_HANDLE = re.compile(r"textureSize\(\w*_tcb_([0-9A-F]+)")
SWIZZLE = re.compile(r"0:(\d+)\(\d+\): error: invalid swizzle")
# Mesa refuses the binding of the 17th buffer, or the number of them all.
SBUF_LIMIT = re.compile(r"SSBO binding points|shader storage blocks \(\d+/\d+\)")


def again(opts, jobs, comp, fails, chosen):
    """Translates and compiles the chosen jobs once more; returns how many of
    them now compile."""
    translate(opts, chosen, fails)
    save_jobs(opts, jobs)
    translated = [job for job in chosen if job["key"] not in fails]
    compile_all(opts, comp, translated)
    return sum(comp[job["key"]][0] == 0 for job in translated)


def retype(opts, job, error):
    """Types the handles whose textureSize lines uam refused: as the shader's
    image of the handle, a plain 2D or none counting as 3D (TXQ carries no
    type, so the translator had guessed 2D). True if a type changed."""
    rows = [int(found.group(1)) - 1 for found in SWIZZLE.finditer(error)]
    if not rows:
        return False
    source = read_glsl(opts, job["key"]).decode(errors="replace").splitlines()
    images = {}
    try:
        for image in (read_note(opts, job["key"]) or {}).get("images", []):
            images[str(image["handle"])] = image["type"]
    except KeyError:
        pass
    types = job.setdefault("sampler_types", {})
    changed = False
    for row in rows:
        text = source[row] if row < len(source) else ""
        for digits in TXQ_HANDLE.findall(text):
            handle = str(int(digits, 16))
            kind = images.get(handle, "Texture3D")
            if kind.startswith("Texture2D") and "Array" not in kind:
                kind = "Texture3D"
            if types.get(handle) != kind:
                types[handle] = kind
                changed = True
    return changed


def txq_retry(opts, jobs, comp, fails, rounds=4):
    """Repeats while a round still changes a type; the keys tried."""
    by_key = {job["key"]: job for job in jobs}
    tried = set()
    for number in range(1, rounds + 1):
        chosen = []
        for key, result in list(comp.items()):
            status, error = result[0], result[1]
            if status != 0 and "invalid swizzle" in error and retype(opts, by_key[key], error):
                chosen.append(by_key[key])
        if not chosen:
            break
        built = again(opts, jobs, comp, fails, chosen)
        tried.update(job["key"] for job in chosen)
        print("o2n_shbuild: 3D size queries, round %d: %d shader(s) tried again, %d now build" % (
            number, len(chosen), built), flush=True)
    return tried


def too_many_buffers(job, comp):
    if job["stage"] != "cs" or job.get("ubo_table_cbuf") or job["key"] not in comp:
        return False
    status, error = comp[job["key"]][:2]
    return status != 0 and SBUF_LIMIT.search(error) is not None


def sbuf_retry(opts, jobs, comp, fails):
    """uam and deko3d bind 16 storage buffers. A Switch 2 compute shader also
    reads uniform buffers through global memory, a binding each; asked for
    "ubo_table_cbuf" the translator reads those as uniform buffers. Returns
    the keys tried."""
    chosen = [job for job in jobs if too_many_buffers(job, comp)]
    if chosen:
        for job in chosen:
            job["ubo_table_cbuf"] = True
        built = again(opts, jobs, comp, fails, chosen)
        print("o2n_shbuild: too many storage buffers: %d shader(s) tried again, %d now build" % (
            len(chosen), built), flush=True)
    return {job["key"] for job in chosen}
