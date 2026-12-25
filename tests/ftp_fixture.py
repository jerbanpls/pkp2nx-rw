# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""A small FTP server for the tests, on this computer only, that shows a
folder as the console's card and can fail as a console does.

  with FtpCard(folder) as server:
      environment = server.environment()    # for scripts/sdftp.py
      server.cut = [("STOR", 1000)]         # hang up after 1000 bytes, once
      server.refuse = {"RNFR": "550 no"}    # answer a command so, always
      server.hang_up = {"NLST"}             # hang up at a command, always
      server.log                            # the commands, in order
"""
import os
import socket
import socketserver
import threading
import time

BLOCK = 1 << 14
CHANGES = ("STOR", "APPE", "DELE", "RMD", "MKD", "RNFR", "RNTO")  # the commands that change the card

# For "python -c": the script given next as it is, but it opens a lost connection again at once.
NO_PAUSES = ("import os, runpy, sys; del sys.argv[0]; "
             "sys.path.insert(0, os.path.join(os.path.dirname(sys.argv[0]), '../../scripts')); "
             "import card_core; card_core.PAUSES = (0,) * 4; "
             "runpy.run_path(sys.argv[0], run_name='__main__')")


class CardIsFull(Exception):
    """The answer to a file that the card has no room for."""


class Session(socketserver.StreamRequestHandler):
    disable_nagle_algorithm = True

    def handle(self):
        self.passive, self.rest, self.old_name = None, 0, None
        self.say("220 test card")
        try:
            for line in self.rfile:
                verb, _, what = line.decode("utf-8").strip().partition(" ")
                verb = verb.upper()
                self.server.log.append(" ".join([verb, what]).strip())
                refused = self.server.refuse.get(verb) or \
                    self.server.refuse.get("%s %s" % (verb, what))
                if verb in self.server.hang_up:
                    return
                if verb in CHANGES and not self.server.finish_change(self.server.log[-1]):
                    return
                if refused:
                    self.say(refused)
                elif not hasattr(self, "do_" + verb):
                    self.say("502 not known")
                elif getattr(self, "do_" + verb)(what) is False:
                    return
        except OSError:
            pass  # the other end is gone
        finally:
            if self.passive:
                self.passive.close()

    def say(self, text):
        self.wfile.write((text + "\r\n").encode("utf-8"))

    def place(self, path):
        parts = [p for p in path.split("/") if p]
        if ".." in parts:
            raise PermissionError(path)
        return os.path.join(self.server.folder, *parts)

    def try_it(self, change, *paths):
        try:
            change(*map(self.place, paths))
        except FileExistsError:
            self.say("550 File exists")
        except OSError as e:
            self.say("550 %s" % e.strerror)
        else:
            self.say("250 done")

    def do_USER(self, _):
        self.say("331 password")

    def do_PASS(self, _):
        self.say("230 in")

    def do_TYPE(self, _):
        self.say("200 type")

    def do_QUIT(self, _):
        self.say("221 bye")
        return False

    def do_REST(self, where):
        self.rest = int(where)
        self.say("350 from there")

    def do_PASV(self, _):
        if self.passive:
            self.passive.close()
        self.passive = socket.create_server(("127.0.0.1", 0))
        port = self.passive.getsockname()[1]
        self.say("227 (127,0,0,1,%d,%d)" % divmod(port, 256))

    def do_CWD(self, path):
        self.say("250 there" if os.path.isdir(self.place(path)) else "550 no folder")

    def do_SIZE(self, path):
        place = self.place(path)
        self.say("213 %d" % os.path.getsize(place) if os.path.isfile(place) else "550 no file")

    def do_DELE(self, path):
        self.try_it(os.unlink, path)

    def do_RMD(self, path):
        self.try_it(os.rmdir, path)

    def do_MKD(self, path):
        self.try_it(os.mkdir, path)

    def do_RNFR(self, path):
        self.old_name = path
        self.say("350 to what")

    def do_RNTO(self, path):
        # As on the console: never over a file that is there.
        if os.path.exists(self.place(path)):
            self.say("550 File exists")
        else:
            self.try_it(os.rename, self.old_name, path)

    def do_NLST(self, path):
        place = self.place(path)
        if not os.path.isdir(place):
            self.say("550 no folder")
            return
        lead = path.rstrip("/") + "/" if self.server.whole_paths else ""
        names = "".join("%s%s\r\n" % (lead, n) for n in os.listdir(place))
        self.transfer(lambda data: data.sendall(names.encode("utf-8")))

    def do_RETR(self, path):
        start, self.rest = self.rest, 0
        if not os.path.isfile(self.place(path)):
            self.say("550 no file")
            return

        room = next((c for c in self.server.cut if c[0] == "RETR"), None)

        def out(data):
            left = room[1] if room else None
            with open(self.place(path), "rb") as f:
                f.seek(start)
                while block := f.read(BLOCK if left is None else min(BLOCK, left)):
                    data.sendall(block)
                    left = None if left is None else left - len(block)
            if room:
                self.server.cut.remove(room)
            return not room
        return self.transfer(out)

    def do_STOR(self, path, mode="wb"):
        if not os.path.isdir(os.path.dirname(self.place(path))):
            self.say("553 no folder")
            return None
        verb = "STOR" if mode == "wb" else "APPE"
        room = next((c for c in self.server.cut if c[0] == verb), None)

        def take(data):
            left = room[1] if room else None
            with open(self.place(path), mode) as f:
                while left != 0:
                    block = data.recv(BLOCK if left is None else min(BLOCK, left))
                    if not block:
                        return True
                    if self.server.room and f.tell() + len(block) > self.server.room[0]:
                        raise CardIsFull(self.server.room[1])
                    f.write(block)
                    left = None if left is None else left - len(block)
                    time.sleep(self.server.pause)
            self.server.cut.remove(room)
            return False
        return self.transfer(take, True)

    def do_APPE(self, path):
        return self.do_STOR(path, "ab")

    def transfer(self, run, data_arrived=False):
        """Runs the transfer on the data connection; False hangs up."""
        self.say("150 go")
        data, _ = self.passive.accept()
        try:
            with data:
                going = run(data)
        except CardIsFull as e:
            self.say(str(e))
            return None
        except OSError:
            if self.server.silent_cuts:
                time.sleep(self.server.silent_cuts.pop(0))
            self.say("426 cut short")
            return None
        if going is False:
            return False
        if self.server.silent and data_arrived:
            time.sleep(self.server.silent.pop(0))
        self.say("226 done")
        return None


class FtpCard(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True

    def __init__(self, folder):
        super().__init__(("127.0.0.1", 0), Session)
        self.folder = str(folder)
        self.log = []
        self.cut = []             # [(STOR, APPE or RETR, bytes)], each once
        self.room = None          # (size no file can grow over, the answer to one that would)
        self.refuse = {}          # {verb or whole command: answer}
        self.hang_up = set()
        self.finish_change = lambda line: True  # False: hang up at this command that changes the card
        self.silent = []          # seconds until a STOR or APPE is answered, each once
        self.silent_cuts = []     # the same for a transfer that the other end cut
        self.pause = 0            # seconds after each block that arrives
        self.whole_paths = False  # NLST answers with paths, not names

    def __enter__(self):
        threading.Thread(target=self.serve_forever, args=(0.02,), daemon=True).start()
        return self

    def __exit__(self, *_):
        self.shutdown()
        self.server_close()

    def environment(self):
        return {**os.environ, "O2N_FTP_HOST": "127.0.0.1", "O2N_VIA": "ftp",
                "O2N_FTP_PORT": str(self.server_address[1])}

    def changes(self):
        """The commands that change the card."""
        return [line for line in self.log if line.split(" ")[0] in CHANGES]
