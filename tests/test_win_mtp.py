"""Exercise the Windows MTP card with the native helper protocol mocked."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock, call, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import o2n_card
import sdftp


ROOT = o2n_card.ROOT
FILE = ROOT + "/文件.bin"
PART = FILE + ".part"
DEVICE = r"\\?\usb#console"
STORAGE = "s10001"


def response(*rows, code=0, error=""):
    return subprocess.CompletedProcess([], code, "\n".join(
        json.dumps(row, ensure_ascii=False) for row in rows), error)


def storage(device=DEVICE, sid=STORAGE, *, root=False, switch=True):
    return dict(device_id=device, device_name="主机", storage_id=sid, storage_name="SD",
                has_root=root, has_switch=switch, root="pkp2nx" if root else "")


def stat(exists=True, is_dir=False, size=3):
    return response(dict(exists=exists, is_dir=is_dir, size=size))


class WinMtpTests(unittest.TestCase):
    def setUp(self):
        # Opening a card sets the folder for the process (o2n_card.use_root).
        o2n_card.ROOT = sdftp.ROOT = ROOT
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.repo = Path(folder.name)
        self.helper = self.repo / "external/bin/o2n-mtp.exe"
        self.helper.parent.mkdir(parents=True)
        self.helper.touch()
        self.flag = 0x08000000
        flag = patch.object(subprocess, "CREATE_NO_WINDOW", self.flag, create=True)
        flag.start()
        self.addCleanup(flag.stop)
        runner = patch("o2n_card.subprocess.run")
        self.run = runner.start()
        self.addCleanup(runner.stop)

    def card(self, *results):
        self.run.side_effect = [response(storage(root=True)), *results]
        return o2n_card.WinMtpCard(self.repo, self.repo)

    def command(self, operation, *args):
        return call([str(self.helper), operation, *args], capture_output=True,
                    encoding="utf-8", stdin=subprocess.DEVNULL, creationflags=self.flag)

    def remote(self, operation, path, *args):
        return self.command(operation, DEVICE, STORAGE, path.strip("/"), *args)

    def test_select_unique_root_then_rediscover_fallback(self):
        self.run.side_effect = [
            response(storage("phone"), storage(root=True)),
            response(storage(sid="empty", switch=False), storage(sid="new")),
        ]
        card = o2n_card.WinMtpCard(self.repo, self.repo)
        self.assertEqual((card.device, card.storage, card.label), (DEVICE, STORAGE, "USB (主机 / SD)"))
        card.made.add(ROOT)
        card.reconnect()
        card.close()
        self.assertEqual(card.storage, "new")
        self.assertEqual(card.made, set())
        self.assertEqual(self.run.call_args_list, [self.command("storages")] * 2)

    def test_selection_errors(self):
        for result, message in [
            (response(), "no MTP device"),
            (response(storage(switch=False)), "create the switch folder"),
            (response(storage(root=True), storage("other", root=True)), "multiple.*pkp2nx"),
            (response(storage(), storage("other")), "multiple.*/switch"),
            (response(code=4, error="open WPD device: access denied"), "access denied"),
        ]:
            with self.subTest(message=message):
                self.run.return_value = result
                with self.assertRaisesRegex(o2n_card.CardError, message):
                    o2n_card.WinMtpCard(self.repo, self.repo)

    def test_missing_helper_and_start_error(self):
        self.helper.unlink()
        with self.assertRaisesRegex(o2n_card.CardError, "Windows toolkit.*build-mtp.sh"):
            o2n_card.WinMtpCard(self.repo, self.repo)
        self.run.assert_not_called()
        self.helper.touch()
        self.run.side_effect = OSError("launch failed")
        with self.assertRaisesRegex(o2n_card.CardError, "Windows MTP storages: launch failed"):
            o2n_card.WinMtpCard(self.repo, self.repo)

    def test_list_and_stat(self):
        card = self.card(response(dict(name="文件.bin", is_dir=False, size=3),
                                  dict(name="games", is_dir=True, size=0)),
                         stat(), stat(is_dir=True, size=0), stat(exists=False, size=None),
                         stat(exists=False, size=None), response())
        self.assertEqual(card.list(ROOT), ["games", "文件.bin"])
        self.assertEqual(card.size(FILE), 3)
        self.assertIsNone(card.size(ROOT + "/games"))
        self.assertFalse(card.exists(PART))
        self.assertIsNone(card.read(PART))
        self.assertEqual(card.list(ROOT + "/absent"), [])
        self.assertEqual(self.run.call_args_list, [
            self.command("storages"), self.remote("list", ROOT), self.remote("stat", FILE),
            self.remote("stat", ROOT + "/games"), self.remote("stat", PART),
            self.remote("stat", PART), self.remote("list", ROOT + "/absent"),
        ])

    def test_remove_tree_uses_typed_nonrecursive_helper_operations(self):
        game = ROOT + "/games/a"
        child = game + "/save"
        missing = response(code=3, error="not found")
        card = self.card(stat(is_dir=True), response({"name": "save"}), stat(),
                         response(), response(), stat(exists=False, size=None),
                         missing, stat(exists=False, size=None))
        card.made.update([ROOT, game, child + "/cached"])
        removed = []
        card.remove_tree(game, removed.append)
        self.assertEqual(removed, [child, game])
        self.assertEqual(card.made, {ROOT})
        card.remove_tree(game, removed.append)
        self.assertEqual(removed, [child, game])
        self.assertEqual(self.run.call_args_list, [
            self.command("storages"), self.remote("stat", game), self.remote("list", game),
            self.remote("stat", child), self.remote("rm", child), self.remote("rmdir", game),
            self.remote("stat", game), self.remote("rm", game), self.remote("stat", game),
        ])

    def test_remove_checks_type_empty_and_owned_paths(self):
        folder = ROOT + "/games/a"
        card = self.card(response(code=3, error="wrong type"),
                         response(code=3, error="folder is not empty"),
                         response(code=4, error="access denied"))
        self.assertFalse(card.remove(folder))
        self.assertFalse(card.rmdir(folder))
        with self.assertRaisesRegex(o2n_card.CardError, "access denied"):
            card.rmdir(folder)
        with self.assertRaisesRegex(o2n_card.CardError, "outside"):
            card.rmdir("/outside")

    def test_get_read_and_full_verification(self):
        card = self.card()

        def transfer(args, **kwargs):
            if args[1] == "stat":
                return stat()
            self.assertEqual(args[1:5], ["get", DEVICE, STORAGE, FILE.strip("/")])
            Path(args[5]).write_bytes(b"abc")
            return response()

        self.run.side_effect = transfer
        local = self.repo / "副本.bin"
        card.get(FILE, local)
        self.assertEqual(self.run.call_args, self.remote("get", FILE, str(local)))
        self.assertEqual(local.read_bytes(), b"abc")
        self.assertEqual(card.read(FILE), b"abc")
        local.write_bytes(b"xxabczz")
        self.assertTrue(card.holds(local, 2, 3, FILE, full=True))
        self.assertFalse(card.holds(local, 0, 3, FILE, full=True))
        before = self.run.call_count
        self.assertTrue(card.holds(local, 0, 3, FILE, full=False))
        self.assertEqual(self.run.call_count, before)

    def test_put_range_via_card_contract(self):
        missing = response(code=3, error="MTP object not found")
        card = self.card(stat(exists=False, size=None), response(), missing, response(),
                         stat(), stat(exists=False, size=None), response())
        local = self.repo / "本地.bin"
        local.write_bytes(b"abcdefg")
        with patch("builtins.print"):
            self.assertEqual(card.put(local, FILE, base=2, size=3), 3)
        self.assertEqual(self.run.call_args_list, [
            self.command("storages"), self.remote("stat", FILE), self.remote("mkdirs", ROOT),
            self.remote("rm", PART), self.remote("put", PART, str(local), "--offset", "2",
                                                "--length", "3"),
            self.remote("stat", PART), self.remote("stat", FILE),
            self.remote("rename", PART, "文件.bin"),
        ])

    def test_zero_byte_send_and_folder_cache(self):
        folder = ROOT + "/a/b"
        card = self.card(response(), response(), response(), response(), response())
        local = self.repo / "empty.bin"
        local.touch()
        progress = Mock()
        card.mkdirs(folder)
        card.mkdirs(folder)
        card.send(local, 0, 0, PART, progress)
        progress.assert_called_once_with(0)
        card.rename(ROOT + "/a", ROOT + "/-new")
        card.mkdirs(folder)
        self.assertEqual(self.run.call_args_list, [
            self.command("storages"), self.remote("mkdirs", folder), self.remote("rm", PART),
            self.remote("put", PART, str(local), "--offset", "0", "--length", "0"),
            self.remote("rename", ROOT + "/a", "-new"), self.remote("mkdirs", folder),
        ])

    def test_missing_access_denied_and_invalid_stat(self):
        card = self.card(response(code=3, error="not found"),
                         response(code=4, error="access denied"), response(code=5, error="no device"),
                         response({"size": 3}), response(code=3, error="not found"))
        self.assertFalse(card.remove(FILE))
        with self.assertRaisesRegex(o2n_card.CardError, "access denied"):
            card.remove(FILE)
        with self.assertRaisesRegex(o2n_card.CardError, "no device"):
            card.list(ROOT)
        with self.assertRaisesRegex(o2n_card.CardError, "invalid Windows MTP stat"):
            card.exists(FILE)
        with self.assertRaisesRegex(o2n_card.CardError, "not found"):
            card.get(FILE, self.repo / "missing.bin")
        with self.assertRaisesRegex(o2n_card.CardError, "outside"):
            card.remove("/outside")
        with self.assertRaisesRegex(o2n_card.CardError, "one folder"):
            card.rename(FILE, ROOT + "/different/file")

    def test_windows_cli_and_environment_usb_routing(self):
        for via, env in ((["--via", "usb"], "ftp"), ([], "usb"), (["--via", "mtp"], "ftp")):
            with self.subTest(via=via, env=env):
                self.run.return_value = response(storage(root=True))
                command = Mock()
                with patch.object(os, "name", "nt"), patch.object(sdftp, "REPO", str(self.repo)), \
                     patch.object(sys, "argv", ["sdftp.py", *via, "ls"]), \
                     patch.dict(os.environ, O2N_VIA=env), patch.dict(sdftp.COMMANDS, ls=command), \
                     patch.object(o2n_card, "mtp_card") as gio:
                    sdftp.main()
                gio.assert_not_called()
                card, args = command.call_args.args
                self.assertIsInstance(card, o2n_card.WinMtpCard)
                self.assertEqual(args, [])
                self.assertEqual(self.run.call_args, self.command("storages"))


if __name__ == "__main__":
    unittest.main()
