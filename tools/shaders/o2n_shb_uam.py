# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""uams that stay open: each takes shaders through a pipe, one after the other
(uam --serve, serve.h in uam/o2n-uam.patch). On Windows a virus scanner looks at
every program that starts and every file it is handed, which took as long as
compiling a small shader."""
import contextlib
import queue
import subprocess

from o2n_shb_tools import CREATE_NO_WINDOW

SAID = b"\4\n"       # ends what uam says about a shader
PER_START = 10       # shaders until a fresh one: what uam does not give back adds up
LARGE = 400 << 10    # bytes of GLSL after which its memory is given back at once


class OpenUams:
    """As many uams as there are compiles at once."""

    def __init__(self, guard, argv, env, timeout):
        self.guard, self.argv, self.env, self.timeout = guard, argv, env, timeout
        self.free = queue.LifoQueue()  # (program, shaders it did)
        self.can = True

    def compile(self, stage, glsl):
        """(what uam said, the module), or None for a shader that needs a uam of
        its own: one that failed, whatever the reason, for only a program
        without a past can tell whether it is the shader's fault."""
        if not self.can:
            return None
        try:
            program, count = self.free.get_nowait()
        except queue.Empty:
            program, count = self._start(), 0
        try:
            answer = self.guard.ask(program, lambda uam: self._talk(uam, stage, glsl),
                                    self.timeout)
        except BaseException:
            self._close(program)
            raise
        if answer is None:
            if count == 0 and program.returncode == 1:
                self.can = False  # an older uam, which knows no --serve
            self._close(program)
            return None
        if count + 1 < PER_START and len(glsl) < LARGE:
            self.free.put((program, count + 1))
        else:
            self._close(program)
        status, said, module = answer
        return (said, module) if status == 0 else None

    def close(self):
        with contextlib.suppress(queue.Empty):
            while True:
                self._close(self.free.get_nowait()[0])

    def _start(self):
        return subprocess.Popen(self.argv + ["--serve"], env=self.env, stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                creationflags=CREATE_NO_WINDOW)

    @staticmethod
    def _close(program):
        """It ends when there is nothing more to read."""
        for pipe in (program.stdin, program.stdout, program.stderr):
            with contextlib.suppress(OSError):
                pipe.close()
        try:
            program.wait(10)
        except subprocess.TimeoutExpired:
            program.kill()
            program.wait()

    @staticmethod
    def _talk(program, stage, glsl):
        program.stdin.write(b"%s %d\n" % (stage.encode(), len(glsl)) + glsl)
        program.stdin.flush()
        said = []
        while True:
            line = program.stderr.readline()
            if line == SAID:
                break
            if not line:
                raise EOFError
            said.append(line)
        status, size = map(int, program.stdout.readline().split())
        module = program.stdout.read(size)
        if len(module) != size:
            raise EOFError
        return status, b"".join(said), module
