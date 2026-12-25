#!/usr/bin/env python3
"""Staged, read-back-verified LSFG cache installer and inspector for Switch cards."""
import hashlib
from pathlib import Path
import re
import subprocess

# The engine passes the card's own folder (o2n_card.use_root).
DEFAULT_TARGET = "/switch/pkp2nx/lsfg/cache"
MAX_CACHE_BYTES = 256 << 20


def _of_the_system(name: str) -> bool:
    """A file that macOS or Windows puts into a folder that is opened there; tools/lsfg/verify.cpp
    has the same rule. It is no part of a cache and never copied."""
    return name.startswith("._") or name.lower() in (".ds_store", "desktop.ini", "thumbs.db")


class StageError(RuntimeError):
    """Raised when local validation, transfer, or promotion fails."""


def _expected_files(cache_dir: Path) -> list[Path]:
    if not cache_dir.is_dir() or cache_dir.is_symlink():
        raise StageError("Select the folder directly containing manifest.bin and modules.")
    manifest = cache_dir / "manifest.bin"
    if not manifest.is_file() or manifest.is_symlink():
        raise StageError("Choose the folder directly containing manifest.bin and the modules.")
    entries = sorted(p for p in cache_dir.iterdir() if not _of_the_system(p.name))
    modules = []
    total = manifest.stat().st_size
    for p in entries:
        if p.is_symlink() or not p.is_file():
            raise StageError(f"Unexpected non-file entry in cache folder: {p.name}")
        if p.name == "manifest.bin":
            continue
        if not re.fullmatch(r"\d{2}\.dksh", p.name):
            raise StageError(f"Unexpected file in cache folder: {p.name}")
        total += p.stat().st_size
        modules.append(p)
    if not modules:
        raise StageError("Cache folder contains no .dksh shader modules.")
    for idx, p in enumerate(modules):
        if p.name != f"{idx:02d}.dksh":
            raise StageError(f"Missing contiguous shader module {idx:02d}.dksh.")
    if total <= 0 or total > MAX_CACHE_BYTES:
        raise StageError("Cache size is outside the allowed 256 MiB bound.")
    return [manifest, *modules]


def validate_local_cache(cache_dir: Path, verify_bin: Path | None = None) -> tuple[list[Path], int]:
    files = _expected_files(cache_dir)
    total = sum(p.stat().st_size for p in files)
    if verify_bin is not None:
        if not verify_bin.is_file():
            raise StageError("Native cache validator (o2n-lsfg-verify) is missing.")
        res = subprocess.run(
            [str(verify_bin), str(cache_dir)],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            timeout=60,
        )
        out = res.stdout.decode(errors="replace").strip() if res.returncode == 0 else ""
        m = re.fullmatch(r"([1-9]\d*) ([1-9]\d*)", out)
        if not m or int(m.group(1)) != len(files):
            raise StageError("Incomplete, corrupt, or incompatible LSFG cache.")
    return files, total


def _paths(target_dir: str) -> tuple[str, str, str]:
    return f"{target_dir}.staging", f"{target_dir}.prev", f"{target_dir}.journal"


def recover_interrupted(card, target_dir: str = DEFAULT_TARGET) -> str | None:
    """Finish or undo an install that stopped part way (the journal is still
    there): keep the new cache when it is complete, else put the previous one
    back. Returns what was done, None when nothing was interrupted."""
    staging, backup, journal = _paths(target_dir)
    if not card.exists(journal):
        return None
    if card.exists(target_dir) and _layout(card, target_dir)["status"] == "ready":
        done = "kept the new cache"
        if card.exists(backup):
            card.remove_tree(backup)
    elif card.exists(backup):
        if card.exists(target_dir):
            card.remove_tree(target_dir)
        card.promote(backup, target_dir)
        done = "restored the previous cache"
    else:
        done = "no complete cache was left; install again"
    if card.exists(staging):
        card.remove_tree(staging)
    card.remove(journal)
    return done


def inspect_lsfg_cache(card, target_dir: str = DEFAULT_TARGET) -> dict:
    """Inspect target card cache layout and return Desktop status."""
    try:
        if card.exists(_paths(target_dir)[2]):
            return {"status": "interrupted", "label": "Interrupted install (repaired by the next install)",
                    "files": 0}
        return _layout(card, target_dir)
    except Exception:
        return {"status": "unknown", "label": "Unknown", "files": 0}


def _layout(card, target_dir: str) -> dict:
    try:
        if not card.exists(target_dir):
            return {"status": "not_installed", "label": "Not installed", "files": 0}
        names = {n for n in card.list(target_dir) if not _of_the_system(n)}
        if "manifest.bin" not in names:
            return {"status": "invalid_cache", "label": "Invalid cache", "files": len(names)}
        dksh = sorted(n for n in names if re.fullmatch(r"\d{2}\.dksh", n))
        if not dksh or len(dksh) + 1 != len(names):
            return {"status": "invalid_cache", "label": "Invalid cache", "files": len(names)}
        for idx, name in enumerate(dksh):
            if name != f"{idx:02d}.dksh" or (card.size(f"{target_dir}/{name}") or 0) <= 0:
                return {"status": "invalid_cache", "label": "Invalid cache", "files": len(names)}
        if (card.size(f"{target_dir}/manifest.bin") or 0) <= 0:
            return {"status": "invalid_cache", "label": "Invalid cache", "files": len(names)}
        return {"status": "ready", "label": "Ready", "files": len(names)}
    except Exception:
        return {"status": "unknown", "label": "Unknown", "files": 0}


def stage_lsfg_cache(
    card,
    cache_dir: Path,
    target_dir: str = DEFAULT_TARGET,
    verify_bin: Path | None = None,
    progress=None,
) -> dict:
    """Stage cache beside target, verify all bytes by readback, promote atomically."""
    files, total = validate_local_cache(cache_dir, verify_bin=verify_bin)
    parent = target_dir.rsplit("/", 1)[0]
    staging, backup, journal = _paths(target_dir)

    card.mkdirs(parent)
    repaired = recover_interrupted(card, target_dir)
    if card.exists(staging):
        card.remove_tree(staging)
    card.mkdirs(staging)

    done = 0
    for f in files:
        data = f.read_bytes()
        expected_sha = hashlib.sha256(data).hexdigest()
        remote = f"{staging}/{f.name}"
        card.put(str(f), remote, full=True, done_before=done, total=total)
        readback = card.read(remote)
        if len(readback) != len(data) or hashlib.sha256(readback).hexdigest() != expected_sha:
            card.remove_tree(staging)
            raise StageError(f"Read-back verification failed for {f.name}.")
        done += len(data)

    had_old = card.exists(target_dir)
    if had_old:
        if card.exists(backup):
            card.remove_tree(backup)
        card.put_bytes(b"promoting\n", journal)
        card.promote(target_dir, backup)

    try:
        card.promote(staging, target_dir)
        status = _layout(card, target_dir)
        if status["status"] != "ready" or status["files"] != len(files):
            raise StageError("Final cache validation failed after promotion.")
        for f in files:
            if card.size(f"{target_dir}/{f.name}") != f.stat().st_size:
                raise StageError(f"Final size mismatch for {f.name}.")
    except Exception as exc:
        if card.exists(target_dir):
            card.remove_tree(target_dir)
        if had_old and card.exists(backup):
            card.promote(backup, target_dir)
        if card.exists(staging):
            card.remove_tree(staging)
        if card.exists(journal):
            card.remove(journal)
        if isinstance(exc, StageError):
            raise
        raise StageError(f"Cache promotion failed and was rolled back: {exc}") from exc

    if had_old and card.exists(backup):
        card.remove_tree(backup)
    if card.exists(journal):
        card.remove(journal)
    result = {"files": len(files), "bytes": total, "target": target_dir, "status": "ready"}
    if repaired:
        result["repaired"] = repaired
    return result
