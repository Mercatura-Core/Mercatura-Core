#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license, see the accompanying file COPYING.
"""Exercise actual fail-fast reporting with an owned driver and grandchild."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(os.name == 'posix', 'POSIX process group regression')
class FunctionalCleanupTest(unittest.TestCase):
    def test_failfast_reaps_tree_and_preserves_controller(self):
        self.exercise_cleanup(external_term=False)

    def test_sigterm_reaps_owned_sessions(self):
        self.exercise_cleanup(external_term=True)

    def exercise_cleanup(self, *, external_term):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            tests = root / 'test/functional'
            tests.mkdir(parents=True)
            (root / 'tmp').mkdir()
            (tests / 'create_cache.py').write_text('')
            (tests / 'failure.py').write_text('''import pathlib, time
while not pathlib.Path(__file__).with_name('child.pid').exists():
    time.sleep(.01)
print('intentional regression failure', flush=True)
raise SystemExit(7)
''')
            if external_term:
                (tests / 'failure.py').write_text('import time; time.sleep(120)')
            (tests / 'waiting.py').write_text('''import os, pathlib, signal, subprocess, sys, time
child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(120)'])
def stop(*_):
    child.terminate()
    child.wait(timeout=5)
    raise SystemExit(0)
signal.signal(signal.SIGTERM, stop)
signal.signal(signal.SIGINT, stop)
pathlib.Path(__file__).with_name('child.pid').write_text(str(child.pid))
time.sleep(120)
''')
            script = '''import sys
from collections import deque
sys.path.insert(0, sys.argv[1] + '/test/functional')
import test_runner
# Full run_tests path must report the failure and return 1, not SIGKILL.
test_runner.run_tests(test_list=deque(['failure.py', 'waiting.py']),
    build_dir=sys.argv[2], tmpdir=sys.argv[2] + '/tmp', jobs=2,
    failfast=True, use_term_control=False)
'''
            controller = subprocess.Popen([sys.executable, '-c', script, str(ROOT), str(root)],
                                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            try:
                if external_term:
                    deadline = time.monotonic() + 10
                    while not (tests / 'child.pid').exists():
                        self.assertLess(time.monotonic(), deadline, 'Owned driver did not start')
                        time.sleep(.02)
                    controller.terminate()
                stdout, stderr = controller.communicate(timeout=25)
            finally:
                if controller.poll() is None:
                    controller.terminate()
                    controller.communicate(timeout=25)
            self.assertEqual(controller.returncode, 143 if external_term else 1, stdout + stderr)
            if not external_term:
                self.assertIn('intentional regression failure', stdout)
                self.assertIn('Failed', stdout)
            self.assertIn('Stopping unfinished test waiting.py', stderr)
            with self.assertRaises(ProcessLookupError):
                os.kill(int((tests / 'child.pid').read_text()), 0)


if __name__ == '__main__':
    unittest.main()
