# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Whether the game's shader pack is still good: built by the app from this
dump, or chosen by hand, and by which compiler."""
import os
import sys

import engine_copied as record
import engine_core as core
import engine_dumps as dumps
import engine_profiles as profiles
import engine_work as work

PACK_CHECK_NAME = "pack-check.json"  # in the work folder: the check of a pack chosen by hand
ON_CONSOLE = ("Not on this PC anymore, but your Switch has the %s copied before, so the "
              "game runs. Build it again only for a new game version, or when this step "
              "asks for it.")


def uam_now():
    """The compiler the builds use now."""
    return core.shbuild_mod().uam_path(core.REPO)


def read_tools_stamp(build_dir):
    """(uam hash, uam source id) of the last build there, from the tools.json
    o2n_shbuild.py writes; (None, None) without one."""
    tools = core.read_json(os.path.join(build_dir, "tools.json"))
    if not isinstance(tools, dict):
        return None, None
    return tools.get("uam") or None, tools.get("uam_id") or None


def keep_built_uam(folder, build_dir):
    """A finished pack from before its uam was recorded gets it now, while
    tools.json still names it: the next build rewrites that file first, and
    may stop."""
    built = work.read_built(folder)
    if not built or built.get("uam"):
        return
    uam, uam_id = read_tools_stamp(build_dir)
    if not uam:
        return
    named = {"uam": uam, "uam_id": uam_id} if uam_id else {"uam": uam}
    work.write_job(folder, built={**built, **named})


def uam_changed(folder, built):
    """Whether today's uam would build the recorded pack differently. A record
    without one goes by the work folder's tools.json."""
    uam = uam_now()
    old, old_id = built.get("uam"), built.get("uam_id")
    if not old:
        old, old_id = read_tools_stamp(os.path.join(work.job_dir(folder), "build"))
    if not (old and os.path.isfile(uam)):
        return False
    try:
        reaches = core.shbuild_mod().uam_reaches(uam, old, old_id)
    except Exception:  # not to be told: the pack stays as it is
        return False
    return bool(reaches)


def _pack_files(pack):
    """[name, size, date] of the pack files in the pack's folder."""
    home = os.path.dirname(os.path.abspath(pack))
    found = []
    for name in sorted(os.listdir(home)):
        if name.startswith("shaders.") and name.endswith(".pack"):
            info = os.stat(os.path.join(home, name))
            found.append([name, info.st_size, info.st_mtime_ns])
    return found


def _count_old_shaders(pack):
    sys.path.insert(0, core.repo_path("tools", "host"))
    try:
        import o2n_shpack
    finally:
        sys.path.pop(0)
    return o2n_shpack.old_dfdy_count(pack)


def _old_shaders(folder, pack):
    """Shaders a uam from before the dFdy fix built, counted once per pack."""
    files = _pack_files(pack)
    home = work.job_dir(folder)
    path = os.path.join(home, PACK_CHECK_NAME)
    name = os.path.abspath(pack)
    kept = core.read_json(path)
    if isinstance(kept, dict) and kept.get("pack") == name and kept.get("sig") == files \
            and isinstance(kept.get("old_dfdy"), int):
        return kept["old_dfdy"]
    count = _count_old_shaders(pack)
    os.makedirs(home, exist_ok=True)
    core.write_json(path, {"pack": name, "sig": files, "old_dfdy": count})
    return count


def chosen_pack_advice(folder, pack):
    """Why a pack chosen by hand should be built again, or None. Its
    shaders.uam.json names the uam; an older pack is searched itself."""
    uam = uam_now()
    try:
        builder = core.shbuild_mod()
        old, old_id = builder.read_uam_record(pack)
        if old:
            if os.path.isfile(uam) and builder.uam_reaches(uam, old, old_id):
                return "Built with an older shader compiler, whose shaders differ: build it again."
            return None
        count = _old_shaders(folder, pack)
    except Exception:  # only advice, which must not stop the state command
        return None
    if not count:
        return None
    return "Built before a shader compiler fix (%d shader%s): build it again." % (
        count, "s" if count != 1 else "")


def can_shrink(info):
    """Whether the game's pack is still in the plain form, four times the size,
    or has a part of that form beside it that a cut left there."""
    pack = profiles.local_path(info, "shader_pack")
    if not (pack and os.path.isfile(pack)):
        return False
    try:
        for path in core.sdftp().pack_parts(pack):
            with open(path, "rb") as f:
                if f.read(8) == dumps.PLAIN_PACK:
                    return True
    except OSError:
        pass
    return False


def shaders_to_add(info, folder, good):
    """The game's shaders for which this version has a replacement that a good
    pack lacks. They can be built alone. A pack that is not good, or that lies in
    a folder which is not in use any more, is built again."""
    pack = profiles.local_path(info, "shader_pack")
    if not (good and os.path.isfile(pack) and
            os.path.realpath(pack) == os.path.realpath(work.new_pack(folder))):
        return []
    try:
        lacks, known = core.sdftp().missing_swaps(profiles.profile_dir(folder), pack)
    except (Exception, SystemExit):  # no pack, or a profile that the build then names
        return []
    return sorted({old for olds in lacks.values() for old in olds if int(old, 16) in known})


def pack_state(info, folder):
    """(good, what to show, shaders that failed) for the game's shader pack."""
    pack = profiles.local_path(info, "shader_pack")
    if not pack:
        return False, "Not built yet.", 0
    if not os.path.isfile(pack):
        # A deleted work folder, say: the console keeps the earlier copy.
        if record.on_console(folder, "pack", info):
            return True, ON_CONSOLE % "shader pack", 0
        return False, core.not_there(pack), 0
    built = work.read_built(folder)
    if not built.get("pack") or os.path.abspath(built["pack"]) != os.path.abspath(pack):
        advice = chosen_pack_advice(folder, pack)
        return (False, advice, 0) if advice else (True, pack, 0)
    stamp = built.get("stamp")
    if not work.same_dump(stamp, info):
        return False, "%s was built from another dump or other modules: build it again." % pack, 0
    if work.old_stamp(stamp):
        work.upgrade_built_stamp(folder, info)
    changed = uam_changed(folder, built)
    failed = int(built.get("failed") or 0)
    if changed:
        # A rebuild compiles only what the new uam changes (uam/changes.json).
        return False, "The shader compiler changed since the last build: build it again.", failed
    return True, pack, failed
