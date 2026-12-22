"""gfx.c's caller_priority (boost_caller, boost_low, unboost_caller) and gate.c's table of own
priorities, built from the runtime's own source on the host, under sanitizers."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]


def cut(name,first,last):
    """The source from the line that starts with first up to the one that starts with last."""
    text='\n'+(ROOT/name).read_text(encoding='utf-8')
    a=text.index('\n'+first)+1
    return text[a:text.index('\n'+last,a)+1]


@unittest.skipUnless(shutil.which('cc'), 'host C compiler required')
class CallerPriority(unittest.TestCase):
    def test_a_caller_gets_its_own_priority_back(self):
        parts={'gate_own.inc':cut('src/runtime/gate.c','/* The place of the thread with that id',
                                  'uint32_t o2n_gate_threads('),
               'gfx_boost.inc':'static bool g_own_prio;\nstatic uint64_t g_own_kept;\n'+
                   cut('src/runtime/gfx.c','static int32_t wait_floor(','int32_t o2n_gfx_boost(')}
        with tempfile.TemporaryDirectory() as directory:
            for name,part in parts.items():
                (Path(directory)/name).write_text(part,encoding='utf-8')
            binary=Path(directory)/'caller_priority'
            subprocess.run(['cc','-O1','-g','-Wall','-Wno-unused-function','-fsanitize=address,undefined',
                            '-fno-omit-frame-pointer','-I',directory,str(ROOT/'tests/caller_priority.c'),
                            '-o',str(binary)],check=True)
            result=subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('caller priority passed',result.stdout)


if __name__=='__main__':unittest.main()
