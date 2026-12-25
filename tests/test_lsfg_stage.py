#!/usr/bin/env python3
"""Host tests for staged LSFG cache installation, inspection, and rollback."""
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))

import o2n_card
import o2n_lsfg_stage as stage


def make_valid_cache(folder: Path, modules: int = 3) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "manifest.bin").write_bytes(b"LSFG" + b"\x01" * 60)
    for i in range(modules):
        (folder / f"{i:02d}.dksh").write_bytes(b"DKSH" + bytes([i]) * 32)
    return folder


class CorruptReadCard(o2n_card.LocalCard):
    """LocalCard that corrupts read-back on a named module to force rollback."""
    def __init__(self, root: Path, corrupt_name: str):
        super().__init__(str(root))
        self.corrupt_name = corrupt_name

    def read(self, path: str) -> bytes:
        data = super().read(path)
        if path.endswith("/" + self.corrupt_name):
            return b"\x00" * len(data)
        return data


class FailPromoteCard(o2n_card.LocalCard):
    """LocalCard that fails when promoting staging -> cache to test backup restore."""
    def promote(self, src: str, dst: str):
        if src.endswith(".staging") and dst.endswith("/cache"):
            raise o2n_card.CardError("simulated disconnect")
        super().promote(src, dst)


class Killed(BaseException):
    """The PC tool dying mid-install: no except block of the stager runs."""


class DieAfterOldMovedCard(o2n_card.LocalCard):
    """Dies right after the old cache was moved aside, before the new one is promoted."""
    def promote(self, src: str, dst: str):
        if src.endswith(".staging"):
            raise Killed()
        super().promote(src, dst)


class DieAfterNewPromotedCard(o2n_card.LocalCard):
    """Dies right after the new cache was promoted, before validation and clean-up."""
    def promote(self, src: str, dst: str):
        super().promote(src, dst)
        if src.endswith(".staging"):
            raise Killed()


class LsfgStageTests(unittest.TestCase):
    def test_absent_nested_mixed_and_ready_inspection(self):
        with tempfile.TemporaryDirectory() as td:
            card_root = Path(td) / "sd"
            card_root.mkdir()
            card = o2n_card.LocalCard(str(card_root))
            self.assertEqual(stage.inspect_lsfg_cache(card)["status"], "not_installed")

            nested = card_root / "switch/pkp2nx/lsfg/cache/deadbeef"
            nested.mkdir(parents=True)
            (nested / "manifest.bin").write_bytes(b"old")
            self.assertEqual(stage.inspect_lsfg_cache(card)["status"], "invalid_cache")

            local = make_valid_cache(Path(td) / "local", modules=3)
            res = stage.stage_lsfg_cache(card, local)
            self.assertEqual(res["files"], 4)
            self.assertEqual(stage.inspect_lsfg_cache(card)["status"], "ready")
            self.assertFalse((card_root / "switch/pkp2nx/lsfg/cache.staging").exists())
            self.assertFalse((card_root / "switch/pkp2nx/lsfg/cache.prev").exists())
            self.assertFalse((card_root / "switch/pkp2nx/lsfg/cache.journal").exists())

    def test_files_of_the_system_do_not_stand_in_the_way(self):
        """macOS and Windows put them into a folder that the app shows."""
        with tempfile.TemporaryDirectory() as td:
            card_root = Path(td) / "sd"
            card_root.mkdir()
            card = o2n_card.LocalCard(str(card_root))
            local = make_valid_cache(Path(td) / "local", modules=2)
            for name in (".DS_Store", "._00.dksh", "desktop.ini", "Thumbs.db"):
                (local / name).write_bytes(b"x")
            self.assertEqual(stage.stage_lsfg_cache(card, local)["files"], 3)
            there = card_root / "switch/pkp2nx/lsfg/cache"
            self.assertEqual(sorted(p.name for p in there.iterdir()), ["00.dksh", "01.dksh", "manifest.bin"])
            (there / ".DS_Store").write_bytes(b"x")
            self.assertEqual(stage.inspect_lsfg_cache(card)["status"], "ready")
            (local / "notes.txt").write_bytes(b"x")
            with self.assertRaises(stage.StageError):
                stage.stage_lsfg_cache(card, local)

    def test_corruption_aborts_before_replacing_old_cache(self):
        with tempfile.TemporaryDirectory() as td:
            card_root = Path(td) / "sd"
            old = make_valid_cache(card_root / "switch/pkp2nx/lsfg/cache", modules=2)
            local = make_valid_cache(Path(td) / "local", modules=3)
            bad_card = CorruptReadCard(card_root, "01.dksh")
            with self.assertRaises(stage.StageError):
                stage.stage_lsfg_cache(bad_card, local)
            self.assertTrue((old / "manifest.bin").is_file())
            self.assertFalse((old / "02.dksh").exists())

    def test_promotion_failure_restores_previous_cache(self):
        with tempfile.TemporaryDirectory() as td:
            card_root = Path(td) / "sd"
            old = make_valid_cache(card_root / "switch/pkp2nx/lsfg/cache", modules=2)
            (old / "00.dksh").write_bytes(b"OLD_DATA")
            local = make_valid_cache(Path(td) / "local", modules=3)
            fail_card = FailPromoteCard(card_root)
            with self.assertRaises(stage.StageError):
                stage.stage_lsfg_cache(fail_card, local)
            self.assertEqual((old / "00.dksh").read_bytes(), b"OLD_DATA")
            self.assertEqual(stage.inspect_lsfg_cache(o2n_card.LocalCard(str(card_root)))["status"], "ready")

    def _interrupted(self, td, card_cls):
        card_root = Path(td) / "sd"
        old = make_valid_cache(card_root / "switch/pkp2nx/lsfg/cache", modules=2)
        (old / "00.dksh").write_bytes(b"OLD_DATA")
        local = make_valid_cache(Path(td) / "local", modules=3)
        with self.assertRaises(Killed):
            stage.stage_lsfg_cache(card_cls(card_root), local)
        card = o2n_card.LocalCard(str(card_root))
        self.assertEqual(stage.inspect_lsfg_cache(card)["status"], "interrupted")
        return card_root, card, local

    def test_recover_restores_previous_after_interrupt(self):
        with tempfile.TemporaryDirectory() as td:
            card_root, card, _ = self._interrupted(td, DieAfterOldMovedCard)
            lsfg = card_root / "switch/pkp2nx/lsfg"
            self.assertFalse((lsfg / "cache").exists())  # the state the user would be left in
            self.assertEqual(stage.recover_interrupted(card), "restored the previous cache")
            self.assertEqual((lsfg / "cache/00.dksh").read_bytes(), b"OLD_DATA")
            self.assertEqual(stage.inspect_lsfg_cache(card)["status"], "ready")
            for leftover in ("cache.prev", "cache.staging", "cache.journal"):
                self.assertFalse((lsfg / leftover).exists(), leftover)
            self.assertIsNone(stage.recover_interrupted(card))

    def test_recover_keeps_complete_new_cache(self):
        with tempfile.TemporaryDirectory() as td:
            card_root, card, _ = self._interrupted(td, DieAfterNewPromotedCard)
            lsfg = card_root / "switch/pkp2nx/lsfg"
            self.assertEqual(stage.recover_interrupted(card), "kept the new cache")
            self.assertTrue((lsfg / "cache/02.dksh").is_file())
            self.assertNotEqual((lsfg / "cache/00.dksh").read_bytes(), b"OLD_DATA")
            self.assertFalse((lsfg / "cache.prev").exists())
            self.assertFalse((lsfg / "cache.journal").exists())

    def test_recover_restores_previous_when_new_is_incomplete(self):
        with tempfile.TemporaryDirectory() as td:
            card_root, card, _ = self._interrupted(td, DieAfterNewPromotedCard)
            lsfg = card_root / "switch/pkp2nx/lsfg"
            (lsfg / "cache/01.dksh").unlink()  # a gap: not a complete set
            self.assertEqual(stage.recover_interrupted(card), "restored the previous cache")
            self.assertEqual((lsfg / "cache/00.dksh").read_bytes(), b"OLD_DATA")

    def test_next_install_repairs_then_installs(self):
        with tempfile.TemporaryDirectory() as td:
            card_root, card, local = self._interrupted(td, DieAfterOldMovedCard)
            res = stage.stage_lsfg_cache(card, local)
            self.assertEqual(res["repaired"], "restored the previous cache")
            self.assertEqual(res["files"], 4)
            self.assertEqual(stage.inspect_lsfg_cache(card)["status"], "ready")
            self.assertFalse((card_root / "switch/pkp2nx/lsfg/cache.prev").exists())


if __name__ == "__main__":
    unittest.main()
