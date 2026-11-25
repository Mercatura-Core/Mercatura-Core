#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license, see the accompanying file COPYING.
"""Regression checks for CI failure reporting and workspace protection."""

import argparse
import contextlib
import io
import json
import os
from pathlib import Path
import subprocess
import signal
import sys
import tempfile
import unittest
from unittest.mock import patch

from runner import JobError, JobTimeout, ROOT, Runner, configuration, copy_source


class LocalCIReportingTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="mercatura-local-ci-test-")
        self.addCleanup(self.temp.cleanup)
        self.args = argparse.Namespace(directory=Path(self.temp.name), jobs=4, assume_abort="ci")
        self.runner = Runner(self.args)

    def test_nonzero_subprocess_is_never_passed(self):
        with (Path(self.temp.name) / "failure.log").open("w") as self.runner.log:
            with self.assertRaises(JobError) as caught:
                self.runner.run([sys.executable, "-c", "raise SystemExit(7)"], "test")
        self.assertEqual(caught.exception.category, "test")
        self.assertEqual(self.runner.commands[-1]["exit_code"], 7)

    def test_missing_toolchain_is_distinct(self):
        with (Path(self.temp.name) / "missing.log").open("w") as self.runner.log:
            with self.assertRaises(JobError) as caught:
                self.runner.run([str(Path(self.temp.name) / "missing-compiler")], "compilation")
        self.assertEqual(caught.exception.category, "missing-toolchain")

    def test_failure_does_not_hide_subsequent_job_or_change_user_files(self):
        sentinel = Path(self.temp.name) / "existing-wallet.dat"
        sentinel.write_bytes(b"keep this data")
        with patch.object(self.runner, "inventory"), patch.object(
            self.runner, "native", side_effect=[JobError("dependency", "archive hash mismatch"), None]
        ), contextlib.redirect_stdout(io.StringIO()):
            exit_code = self.runner.execute(["linux-native", "linux-native"])
        report = json.loads((self.runner.report_dir / "report.json").read_text())
        self.assertEqual(exit_code, 1)
        self.assertEqual([row["status"] for row in report["results"]], ["FAIL", "PASS"])
        self.assertEqual(report["results"][0]["category"], "dependency")
        self.assertEqual(sentinel.read_bytes(), b"keep this data")

    def test_native_configuration_comes_from_official_file(self):
        path, settings = configuration("linux-native")
        self.assertEqual(path, "ci/test/00_setup_env_native_linux.sh")
        self.assertIn("-DENABLE_ASSUME_ABORT=ON", settings["BITCOIN_CONFIG"])
        self.assertEqual(settings["RUN_FUNCTIONAL_TESTS"], "true")

    def test_workspace_lock_rejects_concurrent_runner(self):
        import fcntl
        with (Path(self.temp.name) / "runner.lock").open("a") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            result = subprocess.run([sys.executable, ROOT / "ci/local/runner.py", "--directory",
                                     self.temp.name], capture_output=True, text=True, check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("another local CI run", result.stderr)

    def test_corrupt_test_asset_fails_without_overwriting_cache(self):
        asset = Path(self.temp.name) / "scratch/qa-assets/unit_test_data/script_assets_test.json"
        asset.parent.mkdir(parents=True)
        asset.write_bytes(b"incomplete download")
        self.runner.log = io.StringIO()
        with self.assertRaises(JobError) as caught:
            self.runner.prepare_assets(Path(self.temp.name))
        self.assertEqual(caught.exception.category, "dependency")
        self.assertEqual(asset.read_bytes(), b"incomplete download")

    def test_timeout_reaps_its_child(self):
        pidfile = Path(self.temp.name) / "child.pid"
        script = "import os,time,pathlib; pathlib.Path(__import__('sys').argv[1]).write_text(str(os.getpid())); time.sleep(30)"
        def timeout(_signum, _frame):
            raise JobTimeout
        previous = signal.signal(signal.SIGALRM, timeout)
        self.runner.log = io.StringIO()
        # Popen needs a real file descriptor, so use a dedicated temporary log.
        try:
            with (Path(self.temp.name) / "timeout.log").open("w") as self.runner.log:
                signal.setitimer(signal.ITIMER_REAL, 0.3)
                with self.assertRaises(JobTimeout):
                    self.runner.run([sys.executable, "-c", script, pidfile])
            with self.assertRaises(ProcessLookupError):
                os.kill(int(pidfile.read_text()), 0)
        finally:
            signal.setitimer(signal.ITIMER_REAL, 0)
            signal.signal(signal.SIGALRM, previous)

    def test_remote_docker_is_rejected_before_contact(self):
        self.runner.log = io.StringIO()
        with patch.dict(os.environ, {"DOCKER_HOST": "ssh://remote-builder", "DOCKER_CONTEXT": ""}), patch.object(
            self.runner, "require"
        ), patch("runner.subprocess.check_output", side_effect=AssertionError("must not contact remote Docker")):
            with self.assertRaises(JobError) as caught:
                self.runner.docker_prerequisites()
        self.assertEqual(caught.exception.category, "infrastructure")

    def test_restored_older_source_invalidates_objects_but_unchanged_source_does_not(self):
        original = Path(self.temp.name) / "original.h"
        target = Path(self.temp.name) / "snapshot.h"
        original.write_bytes(b"changed source")
        target.write_bytes(b"old source")
        os.utime(original, (1, 1))
        os.utime(target, (2, 2))
        copy_source(original, target)
        self.assertEqual(target.read_bytes(), b"changed source")
        self.assertGreater(target.stat().st_mtime, 2)
        timestamp = target.stat().st_mtime_ns
        copy_source(original, target)
        self.assertEqual(target.stat().st_mtime_ns, timestamp)


if __name__ == "__main__":
    unittest.main()
