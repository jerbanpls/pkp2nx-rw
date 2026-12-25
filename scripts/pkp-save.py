#!/usr/bin/env python3
"""Move a Pokopia save to a Switch 1 running PKP2NX, or from it to an emulator.

usage: scripts/pkp-save.py <command> ...

No conversion is needed: PKP2NX runs the game's own code, so the save is the
same set of folders everywhere: S00 (SYDAT.BIN), G00 (CMNDAT.BIN and the
STGDAT/SCSHDAT files), B00 (the game's backup copy of G00) and E00. The one
thing that differs is the save manager's header. JKSV, which restores saves
on the Switch, keeps each backup as a zip in sdmc:/JKSV/<game>/ with a file
.nx_save_meta.bin that belongs to the console and slot it came from. A zip
restored with another console's header loads as an empty save, so make-zip
takes the header from a backup the receiving console made of its own save.

The tool never changes or deletes a source, never writes to the SD card (copy
the zip there yourself, docs/save-transfer.md) and, in an emulator, moves the
save that was there aside into "<folder>.before-<time>", never deleted.

Commands:
  find
      List the Pokopia saves in this PC's emulators (Eden, Citron, Sudachi,
      suyu, yuzu, Ryujinx; Linux, Flatpak, Windows and macOS folders).
  make-zip <save> --header <JKSV zip from the receiving Switch> --out <file.zip>
      Build a zip JKSV restores: the header's .nx_save_meta.bin plus the
      save's folders. <save> is a number from `find`, a folder holding G00
      and S00 (or above it, as a PC recomp's save/account/<id>/), or a zip
      holding such a folder (another JKSV backup, a PC recomp's save zip).
  extract <save> --out DIR
      Copy a save (any form make-zip takes, a JKSV zip included) to DIR as
      plain folders, without the JKSV header: for an emulator or a PC recomp.
  to-emulator <save> <emulator save folder>
      Put a save (any form above) into an emulator's Pokopia save folder, as
      `find` lists it. Run the game in the emulator once first.
  pull --out DIR [--via ftp|usb|DIR] [--jksv /JKSV]
      Copy the JKSV zips of Pokopia from the Switch to DIR (reads only; the
      ways and .env settings of scripts/sdftp.py).

Close the game or emulator before moving a save, and keep a backup.
"""
import ftplib
import io
import os
import shutil
import sys
import tempfile
import time
import zipfile
import zlib
from pathlib import Path, PurePosixPath

EMUS_NAND = ("eden", "citron", "sudachi", "suyu", "yuzu")
HEADER = ".nx_save_meta.bin"
GAME_FILES = ("G00/CMNDAT.BIN", "S00/SYDAT.BIN")  # no save is one without them


def die(msg):
    print("pkp-save: " + msg, file=sys.stderr)
    sys.exit(1)


def is_save(d):
    return (d / "G00").is_dir() and (d / "S00").is_dir()


def has_game_files(d):
    return all((d / name).is_file() and (d / name).stat().st_size for name in GAME_FILES)


def stamp():
    return time.strftime("%Y%m%d-%H%M%S")


# --- emulators on this PC ------------------------------------------------------------------

def data_dirs():
    home = Path.home()
    if sys.platform == "win32":
        bases = [Path(os.environ.get("APPDATA") or home / "AppData/Roaming")]
    elif sys.platform == "darwin":
        bases = [home / "Library/Application Support"]
    else:
        bases = [Path(os.environ.get("XDG_DATA_HOME") or home / ".local/share"),
                 Path(os.environ.get("XDG_CONFIG_HOME") or home / ".config")]
        flat = home / ".var/app"
        for app in sorted(flat.iterdir()) if flat.is_dir() else []:
            bases += [app / "data", app / "config"]
    out, seen = [], set()
    for b in bases:
        for name in EMUS_NAND:
            for cand in (b / name, b / name.capitalize()):
                if cand.is_dir() and cand.resolve() not in seen:
                    seen.add(cand.resolve())
                    out.append((name.capitalize(), "nand", cand))
        for cand in (b / "Ryujinx", b / "ryujinx"):
            if cand.is_dir() and cand.resolve() not in seen:
                seen.add(cand.resolve())
                out.append(("Ryujinx", "bis", cand))
    return out


def subdirs(d):
    try:
        return sorted(p for p in d.iterdir() if p.is_dir())
    except OSError:
        return []


def whole_zip(path):
    """Whether a file is a zip with nothing missing or damaged in it."""
    try:
        with zipfile.ZipFile(path) as z:
            return z.testzip() is None
    except (zipfile.BadZipFile, EOFError, NotImplementedError, RuntimeError, ValueError, zlib.error):
        return False


def newest(d):
    best = 0.0
    for p in d.rglob("*"):
        try:
            if p.is_file():
                best = max(best, p.stat().st_mtime)
        except OSError:
            pass
    return best


def find_saves():
    found = []
    for emu, kind, root in data_dirs():
        if kind == "nand":  # <data>/nand/user/save/0000000000000000/<user>/<the game's folder>
            for user in subdirs(root / "nand/user/save/0000000000000000"):
                for t in subdirs(user):
                    if ".before-" in t.name or ".incoming-" in t.name:
                        continue  # a save this tool set aside
                    if is_save(t) and has_game_files(t):
                        found.append((emu, t))
        else:  # <data>/bis/user/save/<save id>/0; 1 is the copy the emulator works on
            for sid in subdirs(root / "bis/user/save"):
                for t in (sid / "0", sid / "1"):
                    if is_save(t) and has_game_files(t):
                        found.append((emu, t))
                        break
    found.sort(key=lambda e: newest(e[1]), reverse=True)
    return found


# --- a save in any form, as a folder -------------------------------------------------------

def saves_in_zip(z):
    """The folders inside zip z that are saves with the game's data ("" for the zip's top)."""
    sizes = {i.filename: i.file_size for i in z.infolist()}
    tops = [n[:-len(GAME_FILES[0])] for n in sizes if ("/" + n).endswith("/" + GAME_FILES[0])]
    return sorted(top.rstrip("/") for top in tops if all(sizes.get(top + n) for n in GAME_FILES))


def saves_in_folder(p):
    """The folders in p, or p itself, that are saves with the game's data."""
    if is_save(p):
        return [p] if has_game_files(p) else []
    return [c for c in sorted(p.rglob("*")) if c.is_dir() and is_save(c) and has_game_files(c)]


def the_one(found, p, choose):
    """The only save in `found`; which of several to take, only the player can say."""
    if not found:
        die("%s holds no whole Pokopia save (%s, with the game's data in them). Copy the save "
            "again." % (p, " and ".join(GAME_FILES)))
    if len(found) > 1:
        die("%s holds %d saves. %s\n%s" % (p, len(found), choose,
                                          "\n".join("  %s" % (f or "(at the top)") for f in found)))
    return found[0]


def materialize(arg, tmp):
    """A folder holding the save's folders (B00, E00, G00, S00, ...)."""
    if arg.isdigit():
        saves = find_saves()
        k = int(arg)
        if not 1 <= k <= len(saves):
            die("no save number %s; run `find` first" % arg)
        return saves[k - 1][1]
    p = Path(arg).expanduser()
    if p.is_file() and zipfile.is_zipfile(p):
        if not whole_zip(p):
            die("%s is damaged; use another backup" % p)
        with zipfile.ZipFile(p) as z:
            prefix = the_one(saves_in_zip(z), p, "Unpack it, then give the folder of the one you want:")
            out = Path(tmp) / "save"
            out.mkdir()
            for info in z.infolist():
                n = PurePosixPath(info.filename)
                if prefix and not n.is_relative_to(prefix):
                    continue  # beside the save (a PC recomp's play_time.ini, .meta)
                rel = n.relative_to(prefix) if prefix else n
                if info.is_dir() or not rel.parts or rel.name == HEADER or ".." in rel.parts:
                    continue
                if rel.parts[0][:1] not in ("B", "E", "G", "S") or len(rel.parts) < 2:
                    continue  # only the save's own folders
                dst = out.joinpath(*rel.parts)
                dst.parent.mkdir(parents=True, exist_ok=True)
                with z.open(info) as src, open(dst, "wb") as f:
                    shutil.copyfileobj(src, f)
            return out
    if p.is_dir():
        found = the_one(saves_in_folder(p), p, "Give the folder of the one you want:")
        print("Using the save in %s" % found)
        return found
    die("%s is no folder and no zip" % p)


def save_entries(d):
    """The save's files, as (path inside the save, local path), folders only (no loose files)."""
    out = []
    for sub in sorted(x for x in d.iterdir() if x.is_dir()):
        for f in sorted(sub.rglob("*")):
            if f.is_file():
                out.append((f.relative_to(d).as_posix(), f))
    return out


# --- commands ------------------------------------------------------------------------------

def take(args, opt, default=None):
    if opt in args:
        i = args.index(opt)
        if i + 1 >= len(args):
            die(opt + " needs a value")
        v = args[i + 1]
        del args[i:i + 2]
        return v
    return default


def cmd_find(_args):
    saves = find_saves()
    if not saves:
        print("No Pokopia save found in this PC's emulator folders. Pass the save folder or zip "
              "to make-zip instead.")
        return
    for k, (emu, path) in enumerate(saves, 1):
        t = time.strftime("%Y-%m-%d %H:%M", time.localtime(newest(path)))
        print("%d  %-18s last changed %s  %s" % (k, emu, t, path))


def cmd_make_zip(args):
    header = take(args, "--header")
    out = take(args, "--out")
    if not header or not out or len(args) != 1:
        die("usage: make-zip <save> --header <JKSV zip from the receiving Switch> --out <file.zip>")
    hp = Path(header).expanduser()
    if not (hp.is_file() and zipfile.is_zipfile(hp)):
        die("%s is not a zip: give a backup JKSV made on the receiving Switch" % hp)
    with zipfile.ZipFile(hp) as z:
        if HEADER not in z.namelist():
            die("%s has no %s: is it a JKSV backup?" % (hp, HEADER))
        meta = z.read(HEADER)
    op = Path(out).expanduser()
    if op.exists():
        die("%s exists already" % op)
    if op.suffix.lower() != ".zip":
        die("--out must end in .zip (JKSV lists zips)")
    with tempfile.TemporaryDirectory() as tmp:
        src = materialize(args[0], tmp)
        entries = save_entries(src)
        op.parent.mkdir(parents=True, exist_ok=True)
        part = op.with_name(op.name + ".part")
        with zipfile.ZipFile(part, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr(HEADER, meta)
            for folder in sorted({n.split("/")[0] for n, _ in entries}):
                z.writestr(folder + "/", b"")
            for name, local in entries:
                z.write(local, name)
        with zipfile.ZipFile(part) as z:
            bad = z.testzip()
            if bad:
                die("the new zip failed its check at " + bad)
        part.rename(op)
    print("Made %s (%d files, header from %s)." % (op, len(entries), hp.name))
    print("Copy it to sdmc:/JKSV/<the game's folder>/ on that Switch and restore it in JKSV "
          "for the same user (docs/save-transfer.md).")


def cmd_extract(args):
    out = take(args, "--out")
    if not out or len(args) != 1:
        die("usage: extract <save> --out DIR")
    dst = Path(out).expanduser()
    if dst.exists():
        die("%s exists already" % dst)
    with tempfile.TemporaryDirectory() as tmp:
        src = materialize(args[0], tmp)
        dst.mkdir(parents=True)
        for name, local in save_entries(src):
            t = dst / name
            t.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(local, t)
    print("Copied the save to %s (G00, S00 and the others; no JKSV header)." % dst)


def cmd_to_emulator(args):
    if len(args) != 2:
        die("usage: to-emulator <save> <emulator save folder>")
    dst = Path(args[1]).expanduser()
    if not dst.is_dir():
        die("%s is not a folder; run the game once in the emulator, then pass the folder "
            "`find` lists" % dst)
    kept = dst.resolve().with_name("0")
    if dst.resolve().name == "1" and kept.is_dir():
        die("Ryujinx makes %s again from %s at each start; give that folder instead" % (dst, kept))
    with tempfile.TemporaryDirectory() as tmp:
        src = materialize(args[0], tmp)
        if src.resolve() == dst.resolve():
            die("source and destination are the same folder")
        stage = dst.parent / (dst.name + ".incoming-" + stamp())
        stage.mkdir()
        for name, local in save_entries(src):
            t = stage / name
            t.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(local, t)
    aside = dst.parent / (dst.name + ".before-" + stamp())
    dst.rename(aside)
    stage.rename(dst)
    print("Done. The emulator's previous save is kept at %s" % aside)


def fetch_backup(card, path, target):
    """A backup from the card to `target`, which gets its name only once it is
    whole. False for one that is damaged on the card already."""
    part = target.with_name(target.name + ".part")
    try:
        size = card.size(path)
        card.steady(lambda: card.get(path, str(part)))
        if part.stat().st_size != size:
            die("the copy of %s is not complete; run pull again" % path)
        if not whole_zip(part):
            return False
        part.replace(target)
        return True
    finally:
        part.unlink(missing_ok=True)


def cmd_pull(args):
    out = take(args, "--out")
    via = take(args, "--via", os.environ.get("O2N_VIA", "ftp"))
    jksv = take(args, "--jksv", "/JKSV").rstrip("/")
    if not out or args:
        die("usage: pull --out DIR [--via ftp|usb|DIR] [--jksv /JKSV]")
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import card_ftp
    import o2n_card  # the repo's card access: FTP, USB or a card folder
    try:
        card = o2n_card.open_card(via)
        try:
            got, damaged = pull_backups(card, jksv, Path(out).expanduser())
        finally:
            card.close()
    except (o2n_card.CardError, OSError) as e:
        die(str(e))
    except (ftplib.Error, EOFError) as e:
        die(card_ftp.in_words(e))
    print("%d zip(s) copied to %s" % (got, out))
    if damaged:
        die("not copied, since they are damaged on the card: %s. Make a new backup in JKSV."
            % ", ".join(damaged))


def pull_backups(card, jksv, dst):
    """Copies what is not in dst yet: (how many zips, the damaged ones)."""
    games = [g for g in card.list(jksv) if "pokopia" in g.lower()]
    if not games:
        die("no Pokopia folder under %s; back the save up in JKSV first" % jksv)
    got, damaged = 0, []
    for g in games:
        for f in card.list(jksv + "/" + g):
            t = dst / g / f
            # Half a file with this name is what a copy of an older version left.
            if not f.lower().endswith(".zip") or t.exists() and whole_zip(t):
                continue
            t.parent.mkdir(parents=True, exist_ok=True)
            if fetch_backup(card, "%s/%s/%s" % (jksv, g, f), t):
                got += 1
                print("copied " + str(t))
            else:
                damaged.append(f)
    return got, damaged


def main():
    if len(sys.argv) < 2 or sys.argv[1] in ("-h", "--help", "help"):
        print(__doc__)
        return
    cmd, args = sys.argv[1], sys.argv[2:]
    fn = {"find": cmd_find, "make-zip": cmd_make_zip, "extract": cmd_extract,
          "to-emulator": cmd_to_emulator, "pull": cmd_pull}.get(cmd)
    if not fn:
        die("unknown command %s (find, make-zip, extract, to-emulator, pull)" % cmd)
    fn(args)


if __name__ == "__main__":
    main()
