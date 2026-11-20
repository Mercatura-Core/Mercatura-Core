#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license.
"""Installed manual must follow the public executable name, not its CMake target."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(os.name == "posix" and shutil.which("cmake") and shutil.which("c++"), "POSIX CMake/C++ fixture tools unavailable")
class InstallTests(unittest.TestCase):
    def test_renamed_executable_installs_matching_manual(self):
        with tempfile.TemporaryDirectory(prefix="mercatura-package-test-") as temporary:
            directory = Path(temporary)
            source, build, installed = [directory / item for item in ("source", "build", "installed")]
            (source / "doc/man").mkdir(parents=True)
            (source / "doc/man/bitcoind.1").write_text("Legacy Bitcoin documentation\n")
            (source / "doc/man/mercaturad.1").write_text("Mercatura documentation\n")
            (source / "main.cpp").write_text("int main() { return 0; }\n")
            (source / "CMakeLists.txt").write_text(f"""
cmake_minimum_required(VERSION 3.22)
project(InstallFixture LANGUAGES CXX)
set(INSTALL_MAN ON)
include("{ROOT / 'cmake/module/InstallBinaryComponent.cmake'}")
add_executable(bitcoind main.cpp)
set_target_properties(bitcoind PROPERTIES OUTPUT_NAME mercaturad)
install_binary_component(bitcoind HAS_MANPAGE)
""")
            commands = [["cmake", "-S", str(source), "-B", str(build), "-DCMAKE_CXX_COMPILER=" + shutil.which("c++")],
                        ["cmake", "--build", str(build)],
                        ["cmake", "--install", str(build), "--component", "bitcoind", "--prefix", str(installed)]]
            for command in commands:
                result = subprocess.run(command, capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertTrue((installed / "bin/mercaturad").exists())
            self.assertTrue((installed / "share/man/man1/mercaturad.1").exists())
            self.assertFalse((installed / "share/man/man1/bitcoind.1").exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
