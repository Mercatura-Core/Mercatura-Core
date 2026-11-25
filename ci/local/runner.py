#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license, see the accompanying file COPYING.
"""Sequential, isolated local CI. See doc/local-ci.md for parity limitations."""

import argparse
import contextlib
import datetime
import fcntl
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import signal
import site
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
CONFIGS = {
    "linux-native": "native_linux",
    "linux-docker": "native_linux",
    "windows-ucrt": "win64",
    "macos-arm64": "mac_cross",
    "macos-x86_64": "mac_cross_intel",
}
EXTRA_JOBS = ("lint", "format", "windows-msvc", "macos-native")


class JobError(Exception):
    def __init__(self, category, message):
        super().__init__(message)
        self.category = category


class JobTimeout(KeyboardInterrupt):
    """Use the same child cleanup as an interrupt, with a distinct report category."""


def configuration(name):
    path = f"ci/test/00_setup_env_{CONFIGS[name]}.sh"
    script = 'source "$1"; python3 -c \'import json,os; print(json.dumps(dict(os.environ)))\''
    result = subprocess.run(["bash", "-ec", script, "local-ci", path], cwd=ROOT,
                            env={"PATH": os.environ["PATH"], "LC_ALL": "C.UTF-8"},
                            text=True, capture_output=True, check=True)
    return path, json.loads(result.stdout)


def copy_source(original, target):
    """Invalidate objects on content changes, even when restored sources have older mtimes."""
    contents = original.read_bytes()
    if not target.is_file() or target.read_bytes() != contents or (
        target.stat().st_mode & 0o777 != original.stat().st_mode & 0o777
    ):
        shutil.copy2(original, target)
        target.touch()
    return contents


class Runner:
    def __init__(self, args):
        self.args = args
        self.base = args.directory.resolve()
        self.base.mkdir(parents=True, exist_ok=True)
        stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")
        self.report_dir = self.base / "runs" / f"{stamp}-{os.getpid()}"
        self.report_dir.mkdir(parents=True)
        self.results = []
        self.revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        self.started = time.monotonic()
        self.env = {k: os.environ[k] for k in ("PATH", "TERM", "LANG") if k in os.environ}
        self.env.update(LC_ALL="C.UTF-8", CMAKE_BUILD_PARALLEL_LEVEL=str(args.jobs),
                        BOOST_TEST_RANDOM="1", CCACHE_MAXSIZE="2G", CCACHE_COMPRESS="1",
                        PYTHONUSERBASE=site.getuserbase())
        self.log = None
        self.commands = []

    def run(self, command, category="infrastructure", cwd=ROOT, env=None, input_path=None, output_path=None):
        command = [str(arg) for arg in command]
        line = "+ " + shlex.join(command)
        if input_path:
            line += f" < {shlex.quote(str(input_path))}"
        if output_path:
            line += f" > {shlex.quote(str(output_path))}"
        print(line, flush=True)
        self.log.write(line + "\n")
        self.log.flush()
        record = {"argv": command, "cwd": str(cwd), "stage": category}
        self.commands.append(record)
        started = time.monotonic()
        try:
            with contextlib.ExitStack() as files:
                stdin = files.enter_context(Path(input_path).open("rb")) if input_path else None
                stdout = files.enter_context(Path(output_path).open("w")) if output_path else self.log
                process = subprocess.Popen(command, cwd=cwd, env=env or self.env, stdin=stdin,
                                           stdout=stdout, stderr=subprocess.STDOUT, start_new_session=True)
                try:
                    returncode = process.wait()
                except KeyboardInterrupt:
                    os.killpg(process.pid, signal.SIGTERM)
                    try:
                        process.wait(timeout=10)
                    except subprocess.TimeoutExpired:
                        os.killpg(process.pid, signal.SIGKILL)
                        process.wait()
                    raise
        except FileNotFoundError as error:
            raise JobError("missing-toolchain", str(error)) from error
        record.update(seconds=round(time.monotonic() - started, 2), exit_code=returncode)
        if output_path:
            record["stdout"] = str(output_path)
        if input_path:
            record["stdin"] = str(input_path)
        if returncode:
            raise JobError(category, f"Command exited {returncode}: {shlex.join(command)}")

    def require(self, *commands):
        for command in commands:
            if not shutil.which(command, path=self.env["PATH"]):
                raise JobError("missing-toolchain", f"Required executable: {command}")

    def docker_prerequisites(self):
        self.require("docker")
        endpoint = os.environ.get("DOCKER_HOST") if not os.environ.get("DOCKER_CONTEXT") else None
        if not endpoint:
            context = json.loads(subprocess.check_output(["docker", "context", "inspect"], text=True))
            endpoint = context[0]["Endpoints"]["docker"]["Host"]
        if not endpoint.startswith(("unix://", "npipe://", "tcp://127.0.0.1:", "tcp://localhost:")):
            raise JobError("infrastructure", "A local Docker endpoint is required; remote Docker is not used")
        self.run(["docker", "info"], "missing-toolchain", env=os.environ.copy())
        self.run(["docker", "buildx", "version"], "missing-toolchain", env=os.environ.copy())

    def inventory(self):
        self.run(["git", "rev-parse", "HEAD"])
        self.run(["git", "status", "--short"])
        self.run(["uname", "-a"])
        disk_paths = [self.base]
        if "microsoft" in platform.release().lower() and Path("/mnt/c").is_dir():
            disk_paths.append(Path("/mnt/c"))
        self.run(["df", "-h", *disk_paths])
        if platform.system() == "Linux":
            self.run(["free", "-h"])
        self.run(["git", "diff", "--", ".github/workflows/ci.yml", "ci/test", "depends"])
        patch = subprocess.check_output(["git", "diff", "--binary", "HEAD"], cwd=ROOT)
        self.log.write(f"Working-tree patch SHA256: {hashlib.sha256(patch).hexdigest()}\n")

    def prepare_assets(self, workspace):
        assets = json.loads((ROOT / "ci/local/assets.json").read_text())
        for name, asset in assets.items():
            destination = workspace / "scratch/qa-assets" / name
            download = not destination.exists()
            candidate = self.report_dir / "script_assets_test.json.part" if download else destination
            if download:
                self.require("curl")
                self.run(["curl", "--fail", "--location", "--connect-timeout", "15", "--max-time", "180",
                          asset["url"], "-o", candidate], "dependency", env=os.environ.copy())
            digest = hashlib.sha256(candidate.read_bytes()).hexdigest()
            self.log.write(f"Asset SHA256 {name}: {digest}\n")
            if digest != asset["sha256"]:
                raise JobError("dependency", f"Asset checksum mismatch: {candidate}; retained for inspection")
            if download:
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.move(candidate, destination)

    def native(self):
        if platform.system() != "Linux" or platform.machine() != "x86_64":
            raise JobError("unsupported-native-platform", "linux-native requires Linux x86_64")
        self.require("cmake", "ctest", "make", self.args.cc, self.args.cxx, "ccache", "pkg-config")
        version_file = self.report_dir / "native-cxx-version.txt"
        self.run([self.args.cxx, "--version"], "missing-toolchain", output_path=version_file)
        version_text = version_file.read_text()
        self.log.write(version_text)
        version = re.search(r"(\d+)\.(\d+)", version_text.splitlines()[0])
        minimum = None
        if "clang" in version_text.lower():
            minimum = (17, 0)
        elif "Free Software Foundation" in version_text:
            minimum = (12, 1)
        if minimum and version and tuple(map(int, version.groups())) < minimum:
            raise JobError("missing-toolchain", f"{self.args.cxx} is below the supported minimum "
                           f"{minimum[0]}.{minimum[1]} (doc/dependencies.md); install a supported compiler "
                           "or run linux-docker with official GCC 13")
        _, config = configuration("linux-native")
        assume = self.args.assume_abort
        options = shlex.split(config["BITCOIN_CONFIG"])
        if assume != "ci":
            options = [v for v in options if not v.startswith("-DENABLE_ASSUME_ABORT=")]
            options.append(f"-DENABLE_ASSUME_ABORT={assume.upper()}")
        mode = "off"
        for option in options:
            if option.startswith("-DENABLE_ASSUME_ABORT="):
                mode = option.split("=", 1)[1].lower()
        compiler_suffix = ""
        if (self.args.cc, self.args.cxx) != ("gcc", "g++"):
            compiler_suffix = "-" + hashlib.sha256(f"{self.args.cc}|{self.args.cxx}".encode()).hexdigest()[:8]
        workspace = self.base / f"linux-native-assume-{mode}{compiler_suffix}"
        workspace.mkdir(exist_ok=True)
        home = workspace / "home"
        home.mkdir(exist_ok=True)
        self.env.update(HOME=str(home), CCACHE_DIR=str(workspace / "ccache"),
                        CCACHE_TEMPDIR=str(workspace / "tmp"))
        (workspace / "tmp").mkdir(exist_ok=True)
        self.env["TMPDIR"] = str(workspace / "tmp")
        self.env["DIR_UNIT_TEST_DATA"] = str(workspace / "scratch/qa-assets/unit_test_data")
        self.log.write("Environment: " + json.dumps(self.env, sort_keys=True) + "\n")
        for command in ([self.args.cc, "--version"], [self.args.cxx, "--version"], ["cmake", "--version"],
                        ["python3", "--version"], ["ccache", "--version"]):
            self.run(command)
        self.prepare_assets(workspace)
        # Copy only dependency definitions and reusable archives; never touch existing builds.
        depends = workspace / "depends"
        files = subprocess.check_output(["git", "ls-files", "-z", "depends"], cwd=ROOT).split(b"\0")
        for filename in filter(None, files):
            source = ROOT / os.fsdecode(filename)
            destination = workspace / os.fsdecode(filename)
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, destination)
        for cache in ("sources", "built"):
            destination = depends / cache
            if not destination.exists() and (ROOT / "depends" / cache).is_dir():
                print(f"Seeding dedicated {cache} cache from checkout (copy, no removal)", flush=True)
                shutil.copytree(ROOT / "depends" / cache, destination)
        host = subprocess.check_output([depends / "config.guess"], text=True).strip()
        compiler_args = []
        if compiler_suffix:
            compiler_args = [f"CC={self.args.cc}", f"CXX={self.args.cxx}"]
        self.run(["make", f"-j{self.args.jobs}", "-C", depends, f"HOST={host}",
                  *compiler_args,
                  *shlex.split(config["DEP_OPTS"]), "LOG=1"], "dependency")
        build = workspace / "build"
        self.run(["cmake", "-S", ROOT, "-B", build,
                  "-DCMAKE_COMPILE_WARNING_AS_ERROR=ON", "-DBUILD_BENCH=ON",
                  "-DBUILD_FUZZ_BINARY=ON", f"-DCMAKE_TOOLCHAIN_FILE={depends / host / 'toolchain.cmake'}",
                  f"-DCMAKE_INSTALL_PREFIX={workspace / 'out'}", "-Werror=dev", *options], "configure")
        self.run(["cmake", "-LA", "-N", build])
        self.run(["cmake", "--build", build, f"-j{self.args.jobs}", "--target", "all", config["GOAL"]],
                 "compilation")
        self.run(["ccache", "--show-stats"])
        failures = []
        tests = [
            ["ctest", "--test-dir", build, "--output-on-failure", f"-j{self.args.jobs}",
             "--timeout", "2400", "--output-junit", self.report_dir / "linux-native-unit.xml"],
            ["python3", build / "test/functional/test_runner.py", f"--jobs={self.args.jobs}",
             "--tmpdirprefix", workspace / "tmp/functional", "--timeout-factor=40",
             "--combinedlogslen=99999999", "--quiet"],
        ]
        for command in tests:
            try:
                self.run(command, "test")
            except JobError as error:
                failures.append(str(error))
        if failures:
            raise JobError("test", "\n".join(failures))

    def snapshot(self, workspace):
        source = workspace / "source"
        if not source.exists():
            self.run(["git", "clone", "--local", "--no-hardlinks", "--no-checkout", ROOT, source])
        else:
            self.run(["git", "-C", source, "fetch", "--no-tags", str(ROOT), "HEAD"])
            revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
            self.run(["git", "-C", source, "update-ref", "HEAD", revision])
        self.run(["git", "-C", source, "read-tree", "HEAD"])
        files = subprocess.check_output(["git", "ls-files", "-z"], cwd=ROOT).split(b"\0")
        paths = {os.fsdecode(name) for name in files if name and (ROOT / os.fsdecode(name)).exists()}
        paths.update(str(path.relative_to(ROOT)) for path in (ROOT / "ci/local").iterdir() if path.is_file())
        snapshot_extras = ("ci/mercatura-local-ci.sh", "doc/local-ci.md",
                           "test/functional/data/mercatura_mainnet_pow.json")
        paths.update(name for name in snapshot_extras if (ROOT / name).is_file())
        manifest = workspace / "source-manifest.json"
        if manifest.exists():
            for old in set(json.loads(manifest.read_text())) - paths:
                # Only remove stale copies previously created by this runner, never builds or caches.
                candidate = source / old
                if candidate.is_file() or candidate.is_symlink():
                    candidate.unlink()
        fingerprint = hashlib.sha256()
        for name in sorted(paths):
            target = source / name
            target.parent.mkdir(parents=True, exist_ok=True)
            contents = copy_source(ROOT / name, target)
            fingerprint.update(os.fsencode(name) + b"\0" + contents)
        manifest.write_text(json.dumps(sorted(paths)) + "\n")
        self.log.write(f"Source content SHA256: {fingerprint.hexdigest()}\n")
        # Include new infrastructure and its recorded fixture in Git-based lint, without changing the real index.
        self.run(["git", "-C", source, "add", "--", "ci/local",
                  *(name for name in snapshot_extras if name in paths)])
        return source

    def docker(self, name):
        if platform.system() != "Linux" or platform.machine() != "x86_64":
            raise JobError("unsupported-native-platform", "Docker CI requires a Linux x86_64 host")
        file_env, config = configuration(name)
        sdk = None
        if "XCODE_VERSION" in config:
            sdk_name = f"Xcode-{config['XCODE_VERSION']}-{config['XCODE_BUILD_ID']}-extracted-SDK-with-libcxx-headers"
            sdk = (self.args.macos_sdk or ROOT / "depends/SDKs" / sdk_name).resolve()
            if sdk.name != sdk_name or not (sdk / "usr/include/c++/v1/__config").is_file() or not (
                sdk / "System/Library/Frameworks"
            ).is_dir():
                raise JobError("missing-toolchain", f"Matching proprietary Apple SDK required: {sdk_name}; "
                               "supply --macos-sdk PATH. No SDK is downloaded automatically.")
            self.log.write(f"Apple SDK: {sdk}\n")
            for metadata in ("SDKSettings.json", "usr/include/c++/v1/__config"):
                if (sdk / metadata).is_file():
                    self.log.write(f"SDK metadata SHA256 {metadata}: "
                                   f"{hashlib.sha256((sdk / metadata).read_bytes()).hexdigest()}\n")
        self.docker_prerequisites()
        workspace = self.base / f"{name}-assume-{self.args.assume_abort}"
        workspace.mkdir(exist_ok=True)
        source = self.snapshot(workspace)
        if config["RUN_UNIT_TESTS"] == "true":
            self.prepare_assets(workspace)
        image = self.args.container_image
        if not image:
            pins = json.loads((ROOT / "ci/local/images.json").read_text())
            base_image = pins[config["CI_IMAGE_NAME_TAG"]]
            context = workspace / "image-context"
            context.mkdir(exist_ok=True)
            shutil.copytree(ROOT / "ci", context / "ci", dirs_exist_ok=True,
                            ignore=shutil.ignore_patterns("scratch", "__pycache__"))
            image = f"mercatura-local-ci-{name}"
            self.run(["docker", "buildx", "build", "--builder", "default", "--load", "--platform=linux/amd64",
                      *(["--network=host"] if self.args.docker_network == "host" else []),
                      "--file", context / "ci/local/imagefile", "--tag", image,
                      "--build-arg", f"CI_IMAGE_NAME_TAG={base_image}",
                      "--build-arg", f"FILE_ENV=./{file_env}", context],
                     "dependency", env=os.environ.copy())
        self.run(["docker", "image", "inspect", image], "dependency", env=os.environ.copy())
        image_id = subprocess.check_output(["docker", "image", "inspect", "--format", "{{.Id}}", image],
                                           text=True, env=os.environ.copy()).strip()
        self.log.write(f"Pinned execution image: {image_id}\n")
        # Both source and outputs are copies in the dedicated workspace. No host HOME is mounted.
        for folder in ("home", "tmp", "scratch", "ccache", "previous_releases", "build"):
            (workspace / folder).mkdir(exist_ok=True)
        for cache in ("sources", "built"):
            destination = source / "depends" / cache
            if not destination.exists() and (ROOT / "depends" / cache).is_dir():
                shutil.copytree(ROOT / "depends" / cache, destination)
        network = self.args.docker_network
        if network == "isolated":
            network_key = hashlib.sha256(str(self.base).encode()).hexdigest()[:8]
            network = f"mercatura-local-ci-{network_key}"
            exists = subprocess.run(["docker", "network", "inspect", network], stdout=subprocess.DEVNULL,
                                    stderr=subprocess.DEVNULL, check=False)
            if exists.returncode:
                self.run(["docker", "network", "create", "--ipv6", "--subnet",
                          f"fd4d:6572:{network_key[:4]}:{network_key[4:]}::/64", network],
                         env=os.environ.copy())
        container_name = f"mercatura-local-ci-{name}-{os.getpid()}"
        (workspace / "phase").write_text("infrastructure\n")
        command = ["docker", "run", "--rm", "--init", "--name", container_name,
                   "--cap-add=LINUX_IMMUTABLE",
                   "--platform=linux/amd64", "--network", network,
                   "--user", f"{os.getuid()}:{os.getgid()}",
                   "--mount", f"type=bind,src={workspace},dst=/local-ci", "--workdir=/local-ci/source"]
        if sdk:
            destination = source / "depends/SDKs" / sdk.name
            destination.mkdir(parents=True, exist_ok=True)
            command.extend(["--mount", f"type=bind,src={sdk},dst=/local-ci/source/depends/SDKs/{sdk.name},readonly"])
        settings = {
            "FILE_ENV": f"./{file_env}", "BASE_ROOT_DIR": "/local-ci/source",
            "BASE_BUILD_DIR": "/local-ci/build", "BASE_SCRATCH_DIR": "/local-ci/scratch",
            "BASE_OUTDIR": "/local-ci/out", "DEPENDS_DIR": "/local-ci/source/depends",
            "CCACHE_DIR": "/local-ci/ccache", "CCACHE_TEMPDIR": "/local-ci/tmp",
            "PREVIOUS_RELEASES_DIR": "/local-ci/previous_releases", "HOME": "/local-ci/home",
            "TMPDIR": "/local-ci/tmp", "MAKEJOBS": f"-j{self.args.jobs}",
            "LOCAL_ASSUME_ABORT": self.args.assume_abort,
        }
        for key, value in settings.items():
            command.extend(["--env", f"{key}={value}"])
        command.extend([image_id, "bash", "ci/local/container.sh"])
        try:
            self.run(command, "infrastructure", env=os.environ.copy())
        except KeyboardInterrupt:
            try:
                self.run(["docker", "stop", "--timeout", "10", container_name], env=os.environ.copy())
            except JobError:
                pass  # The container may already have exited and removed itself.
            raise
        except JobError as error:
            marker = workspace / "phase"
            if marker.exists():
                raise JobError(marker.read_text().strip(), str(error)) from error
            raise

    def lint(self):
        self.docker_prerequisites()
        workspace = self.base / "lint"
        workspace.mkdir(exist_ok=True)
        source = self.snapshot(workspace)
        image = self.args.container_image
        if not image:
            context = workspace / "image-context"
            context.mkdir(exist_ok=True)
            shutil.copytree(ROOT / "ci", context / "ci", dirs_exist_ok=True,
                            ignore=shutil.ignore_patterns("scratch", "__pycache__"))
            shutil.copy2(ROOT / ".python-version", context / ".python-version")
            pins = json.loads((ROOT / "ci/local/images.json").read_text())
            dockerfile = (ROOT / "ci/lint_imagefile").read_text().replace(
                "FROM mirror.gcr.io/ubuntu:24.04",
                f"FROM {pins['mirror.gcr.io/ubuntu:24.04']}\nARG LOCAL_JOBS=4\n"
                "ENV MAKE_OPTS=-j${LOCAL_JOBS}\nENV CARGO_BUILD_JOBS=${LOCAL_JOBS}")
            (context / "lint_imagefile").write_text(dockerfile)
            image = "mercatura-local-ci-lint"
            self.run(["docker", "buildx", "build", "--builder", "default", "--load", "--platform=linux/amd64",
                      *(["--network=host"] if self.args.docker_network == "host" else []),
                      "--file", context / "lint_imagefile", "--tag", image,
                      "--build-arg", f"LOCAL_JOBS={self.args.jobs}", context], "dependency", env=os.environ.copy())
        image_id = subprocess.check_output(["docker", "image", "inspect", "--format", "{{.Id}}", image],
                                           text=True, env=os.environ.copy()).strip()
        self.run(["docker", "image", "inspect", image_id], env=os.environ.copy())
        (workspace / "home").mkdir(exist_ok=True)
        # The official linters may modify their checkout; they only receive this isolated copy.
        container_name = f"mercatura-local-ci-lint-{os.getpid()}"
        command = ["docker", "run", "--rm", "--init", "--name", container_name, "--platform=linux/amd64",
                  *(["--network=host"] if self.args.docker_network == "host" else []),
                  "--user", f"{os.getuid()}:{os.getgid()}",
                  "--mount", f"type=bind,src={source},dst=/bitcoin",
                  "--mount", f"type=bind,src={workspace / 'home'},dst=/local-home",
                  "--env", "HOME=/local-home", "--env", f"CARGO_BUILD_JOBS={self.args.jobs}",
                  image_id, "bash", "-ec",
                  "export PATH=/python_build/bin:$PATH; python3 --version; cargo --version; "
                  "ruff --version; shellcheck --version; dpkg-query -W; exec ci/lint/06_script.sh"]
        try:
            self.run(command, "lint", env=os.environ.copy())
        except KeyboardInterrupt:
            try:
                self.run(["docker", "stop", "--timeout", "10", container_name], env=os.environ.copy())
            except JobError:
                pass
            raise

    def formatting(self):
        self.require(self.args.clang_format)
        self.run([self.args.clang_format, "--version"])
        patch = self.report_dir / "format-input.patch"
        output = self.report_dir / "format-suggestions.patch"
        self.run(["git", "diff", "--no-ext-diff", "--no-color", "-U0", self.args.format_base,
                  "--", "src"], output_path=patch)
        self.run(["python3", ROOT / "contrib/devtools/clang-format-diff.py", "-p1",
                  "-binary", self.args.clang_format], "format", input_path=patch, output_path=output)
        if output.stat().st_size:
            self.log.write(output.read_text())
            raise JobError("format", f"Formatting changes required; see {output}")

    def execute(self, names):
        for name in names:
            started = time.monotonic()
            self.commands = []
            result = {"job": name, "status": "RUNNING", "category": None,
                      "seconds": 0, "commands": self.commands}
            logfile = self.report_dir / f"{name}.log"
            result["log"] = str(logfile)
            self.results.append(result)
            self.write_report()
            print(f"\nStarting {name}; log: {logfile}", flush=True)
            with logfile.open("w", buffering=1) as self.log:
                try:
                    minutes = getattr(self.args, "timeout_minutes", None) or (20 if name == "lint" else 180)
                    signal.setitimer(signal.ITIMER_REAL, minutes * 60)
                    self.inventory()
                    required_gib = 25 if name in ("windows-ucrt", "macos-arm64", "macos-x86_64") else 12
                    if name in ("format", "windows-msvc", "macos-native"):
                        required_gib = 0
                    free_bytes = shutil.disk_usage(self.base).free
                    if "microsoft" in platform.release().lower() and Path("/mnt/c").is_dir():
                        free_bytes = min(free_bytes, shutil.disk_usage("/mnt/c").free)
                    if free_bytes < required_gib * 1024**3:
                        raise JobError("resource", f"Need at least {required_gib} GiB free for {name}")
                    if name == "linux-native":
                        self.native()
                    elif name in CONFIGS:
                        self.docker(name)
                    elif name == "lint":
                        self.lint()
                    elif name == "format":
                        self.formatting()
                    elif name in ("windows-msvc", "macos-native"):
                        raise JobError("unsupported-native-platform",
                                       f"{name} requires the native OS/toolchain; follow doc/local-ci.md's "
                                       "separate procedure. Cross builds do not run these tests.")
                    else:
                        raise JobError("infrastructure", f"No implementation for job: {name}")
                    result["status"] = "PASS"
                except JobError as error:
                    result.update(status="FAIL", category=error.category, message=str(error))
                except JobTimeout:
                    result.update(status="FAIL", category="timeout", message=f"Job exceeded {minutes} minutes")
                except KeyboardInterrupt:
                    result.update(status="FAIL", category="interrupted", message="Run interrupted")
                except (OSError, subprocess.SubprocessError, ValueError, KeyError) as error:
                    result.update(status="FAIL", category="infrastructure", message=str(error))
                finally:
                    signal.setitimer(signal.ITIMER_REAL, 0)
            result.update(seconds=round(time.monotonic() - started, 2), log=str(logfile), commands=self.commands)
            if result["status"] != "PASS":
                print("".join(logfile.read_text(errors="replace").splitlines(keepends=True)[-45:]))
            print(f"{name}: {result['status']} ({result['seconds']}s) {result.get('message', '')}", flush=True)
            self.write_report()
            if result.get("category") == "interrupted":
                break
        print(f"\nReport: {self.report_dir / 'report.md'}", flush=True)
        return int(any(result["status"] != "PASS" for result in self.results))

    def write_report(self):
        report = {"revision": self.revision,
                  "assume_abort": self.args.assume_abort, "parallelism": self.args.jobs,
                  "seconds": round(time.monotonic() - self.started, 2), "results": self.results}
        temporary = self.report_dir / "report.json.tmp"
        temporary.write_text(json.dumps(report, indent=2) + "\n")
        temporary.replace(self.report_dir / "report.json")
        lines = ["# Mercatura local CI", "", f"Revision: `{report['revision']}`",
                 f"Parallelism: {self.args.jobs}; elapsed: {report['seconds']}s", "",
                 "| Job | Status | Category | Seconds | Log |", "| --- | --- | --- | --- | --- |"]
        for result in self.results:
            lines.append(f"| {result['job']} | {result['status']} | {result['category'] or '-'} | "
                         f"{result['seconds']} | [{Path(result['log']).name}]({Path(result['log']).name}) |")
        for result in self.results:
            if result.get("message"):
                lines.extend(["", f"{result['job']}: {result['message']}", ""])
        lines.extend(["", "Cross jobs validate compilation/packaging only; they never count as native runtime tests.",
                      "Native Windows/MSVC and macOS runtime validation require the separate documented procedures.",
                      "Commands, versions, dependency and test output are in the job logs.", ""])
        (self.report_dir / "report.md").write_text("\n".join(lines))


def main():
    parser = argparse.ArgumentParser(prog="mercatura-local-ci.sh", description=__doc__)
    job_names = (*CONFIGS, *EXTRA_JOBS)
    parser.add_argument("--job", action="append", choices=job_names, help="Job to run (repeatable)")
    parser.add_argument("--all", action="store_true", help="Run the entire local matrix sequentially")
    parser.add_argument("--list", action="store_true", help="List supported jobs without running them")
    parser.add_argument("-j", "--jobs", type=int, default=4, help="Parallel build/test workers (default: 4)")
    parser.add_argument("--directory", type=Path, default=ROOT / "work/local-ci", help="Dedicated workspace")
    parser.add_argument("--assume-abort", choices=("ci", "on", "off"), default="ci",
                        help="Use official setting, or a separate ON/OFF diagnostic build")
    parser.add_argument("--container-image", help="Use an existing local CI image (resolved to immutable ID)")
    parser.add_argument("--docker-network", choices=("isolated", "host"), default="isolated",
                        help="Dedicated IPv6 bridge (default), or host networking for WSL NAT issues")
    parser.add_argument("--cc", help="Native C compiler (default: installed GCC 13, then 12, then gcc)")
    parser.add_argument("--cxx", help="Native C++ compiler (default: matching g++)")
    local_format = ROOT / "work/local-ci/tools/clang-format-19.1.7/clang_format/data/bin/clang-format"
    parser.add_argument("--clang-format", default=str(local_format) if local_format.is_file() else "clang-format",
                        help="Formatting executable (prefers the pinned local installation when present)")
    parser.add_argument("--format-base", default="HEAD", help="Format changed src lines since this ref (default: HEAD)")
    parser.add_argument("--timeout-minutes", type=int, help="Per-job limit (default: CI's 180, lint's 20)")
    parser.add_argument("--macos-sdk", type=Path, help="Existing extracted matching Xcode SDK (mounted read-only)")
    args = parser.parse_args()
    if args.cc is None and args.cxx is None:
        for version in (13, 12):
            if shutil.which(f"gcc-{version}") and shutil.which(f"g++-{version}"):
                args.cc, args.cxx = f"gcc-{version}", f"g++-{version}"
                break
    args.cc = args.cc or "gcc"
    args.cxx = args.cxx or "g++"
    def interrupt(_signum, _frame):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, interrupt)
    def timeout(_signum, _frame):
        raise JobTimeout
    signal.signal(signal.SIGALRM, timeout)
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.timeout_minutes is not None and args.timeout_minutes < 1:
        parser.error("--timeout-minutes must be positive")
    if args.all and args.job:
        parser.error("--all and --job are mutually exclusive")
    if args.list:
        print("\n".join(job_names))
        return 0
    args.directory.mkdir(parents=True, exist_ok=True)
    with (args.directory / "runner.lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            parser.error("another local CI run owns this workspace; wait for it to finish")
        selected = list(job_names) if args.all else list(dict.fromkeys(args.job or ["linux-native"]))
        if args.container_image and len(selected) != 1:
            parser.error("--container-image requires a single selected job")
        return Runner(args).execute(selected)


if __name__ == "__main__":
    sys.exit(main())
