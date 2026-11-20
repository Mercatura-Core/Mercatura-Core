#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license.
"""CMake deploy prerequisites with native dummy executables, never real installers.

MINGW selects the Windows rule on this Linux fixture. This tests its dependency
and failure behavior, not Windows compilation, NSIS validity or executable format.
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(os.name == "posix" and shutil.which("cmake") and shutil.which("c++"), "POSIX CMake/C++ fixture tools unavailable")
class DeployTests(unittest.TestCase):
    def configure(self, directory, missing_nsis=False):
        source = directory / "source"
        build = directory / "build"
        source.mkdir()
        (source / "main.cpp").write_text("int main() { return 0; }\n")
        installer = source / "mock-makensis"
        installer.write_text("#!/bin/sh\nset -eu\nfor name in mercatura-qt mercaturad mercatura-cli; do test -f release/$name; done\nprintf 'TEST FIXTURE ONLY\\n' > mercatura-win64-setup.exe\n")
        installer.chmod(0o755)
        find = """
function(find_program variable)
  set(${variable} "${variable}-NOTFOUND" PARENT_SCOPE)
endfunction()
""" if missing_nsis else f'set(MAKENSIS_EXECUTABLE "{installer}")'
        (source / "CMakeLists.txt").write_text(f"""
cmake_minimum_required(VERSION 3.22)
project(DeployFixture LANGUAGES CXX)
set(PROJECT_SOURCE_DIR "{ROOT}")
list(APPEND CMAKE_MODULE_PATH "{ROOT / 'cmake/module'}")
set(MINGW TRUE)
foreach(target bitcoin-qt bitcoind bitcoin-cli)
  add_executable(${{target}} "{source / 'main.cpp'}")
endforeach()
set_target_properties(bitcoin-qt PROPERTIES OUTPUT_NAME mercatura-qt)
set_target_properties(bitcoind PROPERTIES OUTPUT_NAME mercaturad)
set_target_properties(bitcoin-cli PROPERTIES OUTPUT_NAME mercatura-cli)
{find}
include(Maintenance)
add_windows_deploy_target()
""")
        configured = subprocess.run(["cmake", "-S", str(source), "-B", str(build)], capture_output=True, text=True)
        self.assertEqual(configured.returncode, 0, configured.stdout + configured.stderr)
        return build

    def test_clean_deploy_builds_binary_prerequisites(self):
        with tempfile.TemporaryDirectory(prefix="mercatura-deploy-test-") as temporary:
            build = self.configure(Path(temporary))
            result = subprocess.run(["cmake", "--build", str(build), "--target", "deploy", "-j2"], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual((build / "mercatura-win64-setup.exe").read_text(), "TEST FIXTURE ONLY\n")

    def test_missing_nsis_fails_deploy(self):
        with tempfile.TemporaryDirectory(prefix="mercatura-deploy-test-") as temporary:
            build = self.configure(Path(temporary), missing_nsis=True)
            result = subprocess.run(["cmake", "--build", str(build), "--target", "deploy"], capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("NSIS not found", result.stdout + result.stderr)
            self.assertFalse((build / "mercatura-win64-setup.exe").exists())

    def test_missing_zip_fails_macos_deploy(self):
        # Native dummy binaries and a no-op bundle helper exercise CMake's
        # missing-tool result. This does not execute macOS deployment tools.
        with tempfile.TemporaryDirectory(prefix="mercatura-deploy-test-") as temporary:
            source = Path(temporary) / "source"
            build = Path(temporary) / "build"
            for folder in ["share/qt", "src/qt/res/icons", "contrib/macdeploy"]:
                (source / folder).mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / "share/qt/Info.plist.in", source / "share/qt/Info.plist.in")
            (source / "src/qt/res/icons/mercatura.icns").write_bytes(b"TEST FIXTURE ONLY")
            (source / "main.cpp").write_text("int main() { return 0; }\n")
            (source / "contrib/macdeploy/macdeployqtplus").write_text(
                "from pathlib import Path\n"
                "p=Path('dist/Mercatura Core.app/Contents/MacOS/Mercatura-Qt')\n"
                "p.parent.mkdir(parents=True,exist_ok=True)\n"
                "p.write_text('TEST FIXTURE ONLY')\n")
            (source / "CMakeLists.txt").write_text(f"""
cmake_minimum_required(VERSION 3.22)
project(MacDeployFixture LANGUAGES CXX)
list(APPEND CMAKE_MODULE_PATH "{ROOT / 'cmake/module'}")
add_executable(bitcoin-qt main.cpp)
set_target_properties(bitcoin-qt PROPERTIES OUTPUT_NAME mercatura-qt)
install(TARGETS bitcoin-qt RUNTIME DESTINATION bin COMPONENT bitcoin-qt)
add_executable(Python3::Interpreter IMPORTED)
set_target_properties(Python3::Interpreter PROPERTIES IMPORTED_LOCATION "{sys.executable}")
set(CMAKE_SYSTEM_NAME Darwin)
set(CMAKE_HOST_APPLE FALSE)
function(find_program variable)
  set(${{variable}} "${{variable}}-NOTFOUND" PARENT_SCOPE)
endfunction()
include(Maintenance)
add_macos_deploy_target()
""")
            configured = subprocess.run(["cmake", "-S", str(source), "-B", str(build)], capture_output=True, text=True)
            self.assertEqual(configured.returncode, 0, configured.stdout + configured.stderr)
            result = subprocess.run(["cmake", "--build", str(build), "--target", "deploy"], capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("ZIP not found", result.stdout + result.stderr)



if __name__ == "__main__":
    unittest.main(verbosity=2)
