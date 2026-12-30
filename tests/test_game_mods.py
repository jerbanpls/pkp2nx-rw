# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The Pokopia mods that can run without the game: see the two .cpp files."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
MODS = ROOT / "mods/pokopia"
C_FILES = [ROOT / "src/common/wholefile.c", ROOT / "src/common/util.c", ROOT / "src/common/color_table.c"]


class GameModsTest(unittest.TestCase):
    def run_program(self, *sources):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            subprocess.run(["cc", "-std=gnu11", "-I", ROOT / "include", "-c", *C_FILES], cwd=root, check=True)
            subprocess.run(["c++", "-std=c++20", "-Wall", "-Wextra", "-Wno-unused-parameter", "-I", ROOT / "include", "-I", MODS,
                            *sources, *root.glob("*.o"), "-lm", "-o", root / "mods"], check=True)
            subprocess.run([root / "mods", root / "settings"], cwd=ROOT, check=True, stdout=subprocess.DEVNULL)

    def test_craft_range_and_refill_pp(self):
        self.run_program(ROOT / "tests/game_mods.cpp", MODS / "mods/pkp_craft_range.cpp")

    def test_cheaters_chest_and_go_home(self):
        self.run_program(ROOT / "tests/cheaters_chest.cpp", MODS / "mods/pkp_cheaters_chest.cpp", MODS / "mods/pkp_rescue.cpp")

    def test_skip_movies(self):
        self.run_program(ROOT / "tests/skip_movies.cpp", MODS / "mods/pkp_skip_movies.cpp")
    def test_auto_run(self):
        self.run_program(ROOT / "tests/auto_run.cpp", MODS / "mods/pkp_auto_run.cpp")
    def test_hide_info(self):
        self.run_program(ROOT / "tests/hide_info.cpp", MODS / "mods/pkp_hide_info.cpp")
    def test_free_craft(self):
        self.run_program(ROOT / "tests/free_craft.cpp", MODS / "mods/pkp_free_craft.cpp")
    def test_dex_teleport(self):
        self.run_program(ROOT / "tests/dex_teleport.cpp", MODS / "ui/pkp_dex_teleport.cpp", MODS / "ui/pkp_dex_resident.cpp", MODS / "ui/pkp_key_guide.cpp")
    def test_resident_finder(self):
        self.run_program(ROOT / "tests/resident_finder.cpp", MODS / "ui/pkp_resident_finder.cpp", MODS / "ui/pkp_dex_resident.cpp")
    def test_gathering_boost(self):
        self.run_program(ROOT / "tests/gather.cpp", MODS / "mods/pkp_gather.cpp")
    def test_longer_power_ups(self):
        self.run_program(ROOT / "tests/power_ups.cpp", MODS / "mods/pkp_power_ups.cpp")
    def test_legendary_tracker(self):
        self.run_program(ROOT / "tests/legendary.cpp", MODS / "mods/pkp_legendary.cpp")
    def test_bigger_portal_pod(self):
        self.run_program(ROOT / "tests/portal_pod.cpp", MODS / "mods/pkp_portal_pod.cpp")
    def test_minimap(self):
        self.run_program(ROOT / "tests/minimap.cpp", MODS / "mods/pkp_minimap.cpp")
    def test_play_as(self):
        self.run_program(ROOT / "tests/play_as.cpp", MODS / "mods/pkp_play_as.cpp")
    def test_free_building(self):
        self.run_program(ROOT / "tests/free_build.cpp", MODS / "mods/pkp_free_build.cpp")
    def test_own_music(self):
        self.run_program(ROOT / "tests/own_music.cpp", MODS / "mods/pkp_own_music.cpp")

    def test_look_at(self):
        self.run_program(ROOT / "tests/look_at.cpp", MODS / "mods/pkp_look_at.cpp", MODS / "input/pkp_aim.cpp")

    def test_undo(self):
        self.run_program(ROOT / "tests/undo.cpp", MODS / "mods/pkp_undo.cpp")
    def test_resident_battle(self):
        self.run_program(ROOT / "tests/battle.cpp", MODS / "mods/pkp_battle.cpp")
    def test_colors(self):
        self.run_program(ROOT / "tests/colors.cpp", MODS / "mods/pkp_colors.cpp")
    def test_bigger_stacks(self):
        self.run_program(ROOT / "tests/big_stacks.cpp", MODS / "mods/pkp_big_stacks.cpp")

    def test_mouse_aim(self):
        self.run_program(ROOT / "tests/mouse_aim.cpp", MODS / "input/pkp_usb_mouse.cpp")

    def test_camera(self):
        self.run_program(ROOT / "tests/camera.cpp", MODS / "mods/pkp_camera.cpp")

    def test_photo_camera(self):
        self.run_program(ROOT / "tests/photo_camera.cpp", MODS / "mods/pkp_photo_camera.cpp")

    def test_vanilla_mode(self):
        self.run_program(ROOT / "tests/vanilla_mode.cpp", MODS / "pkp_mods.cpp", MODS / "pkp_settings.cpp", MODS / "input/pkp_usb_mouse.cpp",
                         MODS / "mods/pkp_game_fixes.cpp", MODS / "mods/pkp_net_banner.cpp")

    def test_settings_tabs(self):
        self.run_program(ROOT / "tests/skip_build_settings.cpp", MODS / "pkp_settings.cpp", MODS / "ui/pkp_options_mods.cpp",
                         MODS / "ui/pkp_options_items.cpp")

    def test_time_tab(self):
        self.run_program(ROOT / "tests/time_tab.cpp", MODS / "pkp_settings.cpp", MODS / "ui/pkp_options_time.cpp", MODS / "ui/pkp_time.cpp")

    def test_achievements(self):
        self.run_program(ROOT / "tests/achievements.cpp", MODS / "ui/pkp_achievements.cpp", MODS / "ui/pkp_options_achievements.cpp",
                         MODS / "pkp_settings.cpp")

    def test_item_finder(self):
        self.run_program(ROOT / "tests/item_finder.cpp", MODS / "ui/pkp_item_finder.cpp", MODS / "ui/pkp_options_item_finder.cpp")
    def test_daily_checklist(self):
        self.run_program(ROOT / "tests/checklist.cpp", MODS / "ui/pkp_options_checklist.cpp", MODS / "ui/pkp_time.cpp", MODS / "pkp_settings.cpp")
    def test_missing(self):
        self.run_program(ROOT / "tests/missing.cpp", MODS / "ui/pkp_missing.cpp", MODS / "ui/pkp_achievements.cpp", MODS / "ui/pkp_item_edit.cpp",
                         MODS / "pkp_settings.cpp")

    def test_options_tabs(self):
        self.run_program(ROOT / "tests/options_tabs.cpp", MODS / "pkp_settings.cpp")


if __name__ == "__main__":
    unittest.main()
