#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license.
"""Guix archive identity and installer handoff; no real release output."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(shutil.which("bash"), "Bash fixture tool unavailable")
class PackagingTests(unittest.TestCase):
    def test_guix_installer_handoff(self):
        maintenance = (ROOT / "cmake/module/Maintenance.cmake").read_text()
        produced = re.search(r"OUTPUT \$\{PROJECT_BINARY_DIR\}/([a-z0-9-]+-setup\.exe)", maintenance).group(1)
        script = (ROOT / "contrib/guix/libexec/build.sh").read_text()
        handoff = next(line.strip() for line in script.splitlines() if "mv build/" in line and "win64-setup-unsigned.exe" in line)
        with tempfile.TemporaryDirectory(prefix="mercatura-package-test-") as temporary:
            directory = Path(temporary)
            (directory / "build").mkdir()
            (directory / "out").mkdir()
            (directory / "build" / produced).write_text("TEST FIXTURE ONLY\n")
            env = dict(os.environ, OUTDIR=str(directory / "out"), DISTNAME="mercatura-1.0.0")
            result = subprocess.run(["bash", "-c", handoff], cwd=directory, env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual((directory / "out/mercatura-1.0.0-win64-setup-unsigned.exe").read_text(), "TEST FIXTURE ONLY\n")

    def test_guix_default_distribution_identity(self):
        script = (ROOT / "contrib/guix/libexec/prelude.bash").read_text()
        definition = next(line for line in script.splitlines() if line.startswith("DISTNAME="))
        env = dict(os.environ)
        env.pop("DISTNAME", None)
        result = subprocess.run(["bash", "-c", 'VERSION=1.0.0\n' + definition + '\nprintf "%s" "$DISTNAME"'], env=env, capture_output=True, text=True, check=True)
        self.assertEqual(result.stdout, "mercatura-1.0.0")



if __name__ == "__main__":
    unittest.main(verbosity=2)
