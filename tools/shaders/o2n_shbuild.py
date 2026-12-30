# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Builds the shader pack of a game for the Switch 1 GPU from an extraction.

usage: o2n_shbuild.py --profile games/<folder> [options] <extract dir> <work dir>
       o2n_shbuild.py --no-profile [options] <extract dir> <work dir>

<extract dir> is what o2n_shextract.py wrote. <work dir> receives store/
(o2n_shb_store.py), results.tsv, summary.txt and failed.txt; run the same command
again to go on after a stop.

options:
  --profile DIR     games/<folder>. Its shader_swap lines put our own shaders
                    (custom_shaders/<key>.glsl, or .edit for an edit of the
                    game's, o2n_shb_edit.py; a version's own first) into the
                    pack, with the bindings of the shaders they replace
  --no-profile      a test build without replacements
  --keys FILE       build only the keys that start the lines of FILE (a key
                    list, logs/shaders-loaded.txt, logs/shaders-missing.txt);
                    repeatable
  --images FILE     the game's logs/shader-images.txt, repeatable: image loads
                    are translated for the formats the game binds. The lines
                    are remembered in <extract dir>/shader-images.txt
  --pack OUT        write the pack (first part named OUT) and shaders.gsfold
  --base PACK       the pack also gets the shaders of this one that are not
                    built here
  --part-mib N      size of a pack part
  --fix-pack        next to an existing pack, write only the changed shaders,
                    as shaders.fix.pack
  -j N              processes at once, at most (default: CPU threads less two,
                    or less one of up to four)
  --timeout S       seconds for one uam compile (default 3600)
  --mem-gib N       memory the processes together may be counted at, at most
                    (default: what is free, less what is left to other
                    programs: a quarter of the memory, 2 GiB at least)
  --uam PATH        default external/bin/o2n-uam
  --xlate PATH      default external/xlate/o2n_xlate.dll, or o2n_xlate alone
  --maxregs FILE    lines "<key> <registers 16..254>": register limits for uam
  --best-of-two     also build each shader without one translator step and
                    keep the better module
  --one-version     build one way only (the default)
  --host FILE       JSON object of host answers for the translator

Exit status 0 when every shader has a module; failed.txt names the others,
and the status is then 3 when --pack has written its pack without them, else 1.

A work dir is stamped with the tools that made it (tools.json). Another
translator translates everything again, and can be stopped and resumed.
Another uam compiles again what its changes reach
(tools/shaders/uam/changes.json), and whatever had failed or was built
without 'precise'. A shader that crashes uam or runs out of time is tried
without 'precise'; a textureSize on a 3D texture and a compute shader with
too many storage buffers are translated again. docs/usage.md, "Shader pack".
"""
import os
import shutil
import subprocess
import sys

# Also when loaded by path (the desktop engine) or run with python -I.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from o2n_shb_bind import image_formats, known_images, layer_clamps  # noqa: E402
from o2n_shb_compile import UAM_STAGE, Compiler, compile_all, compile_memory  # noqa: E402,F401
from o2n_shb_files import die, pack_glsl, read_json  # noqa: E402
from o2n_shb_jobs import gs_programs, gs_stale, load_extract, make_jobs  # noqa: E402
from o2n_shb_jobs import save_jobs, wanted  # noqa: E402
from o2n_shb_opts import Guard, NoRoom, Opts, default_jobs, step_back  # noqa: E402,F401
from o2n_shb_report import write_reports  # noqa: E402
from o2n_shb_retry import sbuf_retry, txq_retry  # noqa: E402
from o2n_shb_second import second_version  # noqa: E402
from o2n_shb_store import NOTE, Store, carry_over  # noqa: E402
from o2n_shb_swap import build_swaps  # noqa: E402
from o2n_shb_tools import (CREATE_NO_WINDOW, ROOT, UamChanges, file_hash,  # noqa: E402,F401
                           known_uams, read_uam_record, tool_hashes, uam_path,
                           uam_reaches, uam_source_id, write_uam_record, xlate_path)
from o2n_shb_translate import (finish_translation, load_fails, translate,  # noqa: E402
                               translation_plan)

PACK_WITHOUT_SOME = 3  # exit status: the pack is written, but some shaders failed
SHPACK = os.path.join(ROOT, "tools", "host", "o2n_shpack.py")
GSFOLD = os.path.join(ROOT, "tools", "shaders", "o2n_gsfold.py")


def read_extraction(opts):
    """The jobs for the chosen keys, with what is known of their bindings, and
    the listed keys that are not in the extraction."""
    opts.rows = rows = load_extract(opts.extract)
    keys, unknown = wanted(opts, rows)
    if unknown:
        first, count = unknown[0], len(unknown)
        print("o2n_shbuild: %d listed key(s) are not in this extraction, the first is %s" % (
            count, first), flush=True)
    opts.image_lines, added = known_images(opts, rows)
    if opts.image_lines:
        print("o2n_shbuild: %d line(s) say what images the game binds (%d new, all kept in "
              "%s)" % (len(opts.image_lines), added,
                       os.path.join(opts.extract, "shader-images.txt")), flush=True)
    opts.gs_masks, programs = gs_programs(opts, rows)
    if programs is None:
        print("o2n_shbuild: this extraction is from before programs.tsv, so pass-through "
              "geometry shaders copy every attribute. Extracting again makes them cheaper",
              flush=True)
    elif opts.gs_masks:
        print("o2n_shbuild: %d pass-through geometry shader(s) copy only what the %d program(s) in "
              "programs.tsv pass on" % (len(opts.gs_masks), programs), flush=True)
    return make_jobs(opts, rows, keys), unknown


def announce_uam(opts, before):
    """Says what another uam than the folder's means for this build."""
    if not before or before.get("uam") == opts.tools["uam"]:
        return
    judge = UamChanges(opts.uam, opts.tools["uam_id"], known=opts.tools["uam_ids"])
    if judge.steps(judge.id_of(before.get("uam"), before.get("uam_id"))) is None:
        effect = "every source is compiled again"
    else:
        effect = ("a source is compiled again where its changes reach it "
                  "(tools/shaders/uam/changes.json)")
    print("o2n_shbuild: uam changed since this work dir was built: " + effect, flush=True)


def translate_new(opts, jobs):
    """The first translation pass; returns (failures, keys translated)."""
    opts.tools = tool_hashes(opts)
    before = read_json(os.path.join(opts.work, "tools.json"))
    if not isinstance(before, dict):
        before = {}
    known_uams(opts.tools, before)
    fails = load_fails(opts)
    noted = set(opts.store.keys(NOTE))
    xlate = opts.tools["xlate"]
    changed = before.get("xlate") != xlate

    def missing(job):
        return job["key"] not in noted and job["key"] not in fails

    chosen, fails, resumed = translation_plan(
        opts.work, jobs, xlate, before.get("xlate"), fails, missing)
    if resumed:
        print("o2n_shbuild: going on with the translation that was stopped (%d shaders already "
              "done)" % resumed, flush=True)
    elif changed and before:
        print("o2n_shbuild: this work dir was built with another translator, so every "
              "shader is translated again", flush=True)
    announce_uam(opts, before)
    print("o2n_shbuild: %d shaders, %d to translate" % (len(jobs), len(chosen)), flush=True)
    translate(opts, chosen, fails, log=changed, before=len(jobs) - len(chosen))
    finish_translation(opts.work, opts.tools)
    return fails, {job["key"] for job in chosen}


def translate_changed(opts, jobs, fails, redo):
    """Second look once there is GLSL to read: geometry fields, image formats
    and layer clamps. Returns the image notes."""
    def once_more(chosen, message):
        if chosen:
            print(message % len(chosen), flush=True)
            translate(opts, chosen, fails)
            redo.update(job["key"] for job in chosen)
        return bool(chosen)

    def for_bindings(chosen, how):
        # The saved list says what the GLSL was made with: saved before the next
        # step, a stop there does not cost these translations.
        if once_more(chosen, "o2n_shbuild: %d shader(s) translated again " + how):
            save_jobs(opts, jobs)

    once_more(gs_stale(opts, [j for j in jobs if j["key"] not in fails]),
              "o2n_shbuild: %d geometry shader(s) translated again with their new layer or "
              "attribute fields")
    formats, notes = image_formats(opts, jobs)
    for_bindings(formats, "with their bound image formats")
    for_bindings(layer_clamps(opts, jobs), "clamping the layer of a pitch-linear texture")
    return notes


def run_tool(script, args):
    done = subprocess.run([sys.executable, "-I", "-X", "utf8", script] + args, encoding="utf-8",
                          errors="replace", creationflags=CREATE_NO_WINDOW)
    if done.returncode:
        die("%s failed (%d)" % (os.path.basename(script), done.returncode))


def write_pack(opts, picked):
    """The pack, the record of its uam and the geometry fold table."""
    folder = os.path.dirname(os.path.abspath(opts.pack))
    os.makedirs(folder, exist_ok=True)
    args = ["--part-mib", opts.part_mib] if opts.part_mib else []
    if opts.base:
        args += ["--base", opts.base]
    if opts.fix_pack:
        args.append("--fix-pack")
    args.append(opts.pack)
    if picked:  # first named wins: the second version's modules go ahead
        args.append(os.path.join(opts.work, "b"))
    args.append(opts.work)
    run_tool(SHPACK, args)
    write_uam_record(opts.pack, opts.tools)
    # --update: entries for shaders this folder lacks are kept.
    run_tool(GSFOLD, ["--update", os.path.join(folder, "shaders.gsfold"), opts.work])


def take_up(work):
    """Clears what a stopped run left in a work folder, and takes the small
    files of an earlier version into its store."""
    # What the tools hand each other while they run ("in" up to PKP1.4-pre3).
    for name in ("in", "tmp"):
        shutil.rmtree(os.path.join(work, name), ignore_errors=True)

    def say(count, total):
        print("o2n_shbuild: carried over %d of %d" % (count, total), flush=True)

    with Store(work) as store:
        carry_over(store, pack_glsl, say)


def main():
    opts = Opts(sys.argv[1:], __doc__)
    step_back()
    try:
        return build(opts)
    except NoRoom as why:
        opts.store.close()
        die(str(why))


def build(opts):
    os.makedirs(opts.work, exist_ok=True)
    second = os.path.join(opts.work, "b")
    # Copies of modules, from before pick.txt named them.
    shutil.rmtree(os.path.join(second, "pick"), ignore_errors=True)
    for work in (opts.work, second):
        if os.path.isdir(work):
            take_up(work)
    opts.store = Store(opts.work)
    jobs, unknown = read_extraction(opts)
    fails, redo = translate_new(opts, jobs)
    image_notes = translate_changed(opts, jobs, fails, redo)

    comp = {}
    compile_all(opts, comp, [job for job in jobs if job["key"] not in fails])
    retried = txq_retry(opts, jobs, comp, fails)
    retried |= sbuf_retry(opts, jobs, comp, fails)
    picked = {}
    if opts.second:
        picked = second_version(opts, jobs, comp, fails, redo | retried)
    # Last, since they take over the bindings of the shaders they replace.
    ours = build_swaps(opts, jobs, comp, fails)

    opts.store.close()

    complete = write_reports(opts, jobs + ours, comp, fails, retried, picked, unknown,
                             image_notes)
    scratch = os.path.join(opts.work, "tmp")
    if os.path.isdir(scratch) and not os.listdir(scratch):
        os.rmdir(scratch)
    if opts.pack:
        write_pack(opts, picked)
    # On disk before returning: a machine that powers down right after (WSL
    # with its last program gone) would leave new files empty.
    if hasattr(os, "sync"):
        os.sync()
    if complete:
        return 0
    return PACK_WITHOUT_SOME if opts.pack else 1


if __name__ == "__main__":
    sys.exit(main())
