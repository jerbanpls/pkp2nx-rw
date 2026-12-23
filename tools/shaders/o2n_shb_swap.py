# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The profile's shader_swap replacements: our own GLSL, compiled with the
bindings of the shader it stands in for."""
import json

from o2n_shb_compile import compile_all
from o2n_shb_files import die, pack_glsl, read_note, slurp
from o2n_shb_store import GLSL, NOTE


def swap_bindings(opts, new, olds):
    """One binding list for a replacement of several builds of a pass: their
    textures, images and storage buffers must agree, and of the uniform
    buffers it gets those all of them have."""
    listed = [read_note(opts, old) for old in olds]
    first, rest = listed[0], listed[1:]
    for kind in ("textures", "images", "sbufs"):
        if any(other.get(kind) != first.get(kind) for other in rest):
            die("shader_swap replacement %s replaces shaders with other %s (%s); one module "
                "takes the same bindings in all of them" % (new, kind, " ".join(olds)))
    if rest and "cbufs" in first:
        first["cbufs"] = [c for c in first["cbufs"]
                          if all(c in other.get("cbufs", []) for other in rest)]
    return first


def build_swaps(opts, jobs, comp, fails):
    """Adds the replacements of shaders in this build to the store.
    Returns their jobs, {key, stage, swap_of}, for the reports; one whose
    original did not build is entered in `fails`."""
    stage_of = {job["key"]: job["stage"] for job in jobs}
    added, ready, absent = [], [], []
    for new in sorted(opts.swaps):
        olds, source = opts.swaps[new]
        if new in stage_of:
            die("shader_swap replacement %s is the key of one of the game's own shaders; "
                "give it another" % new)
        here = sorted(old for old in olds if old in stage_of)
        if not here:
            absent.append(new)
            continue
        stages = {stage_of[old] for old in here}
        if len(stages) != 1:
            die("shader_swap replacement %s replaces shaders of several stages" % new)
        job = {"key": new, "stage": stages.pop(), "swap_of": here[0]}
        added.append(job)
        broken = next((o for o in here if o in fails or comp.get(o, (1,))[0] != 0), None)
        if broken:
            fails[new] = ("the shader it replaces did not build", broken)
            continue
        bindings = swap_bindings(opts, new, here)
        bindings["key"] = new
        opts.store.put(new, {NOTE: json.dumps(bindings, indent=2).encode(),
                             GLSL: pack_glsl(slurp(source))})
        ready.append(job)
    if absent:
        print("o2n_shbuild: %d shader_swap replacement(s) left out: the shaders they replace "
              "are not in this build (%s)" % (len(absent), " ".join(absent)), flush=True)
    if ready:
        print("o2n_shbuild: %d shader_swap replacement(s) from the profile" % len(ready),
              flush=True)
        compile_all(opts, comp, ready)
    return added
