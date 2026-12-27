"""Build the four E4 packages and verify their public APIs offline. MIT."""
import argparse
from datetime import date
import hashlib
from importlib.metadata import version
import json
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile
import tomllib
import zipfile

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "docs/examples/flagship/sensor_core"
sys.path.insert(0, str(HERE))
from generate_packages import NAME, SPEC, TARGETS, VERSION, generate
from generate_vectors import SEED, generate as vectors

ERRORS = ("EmptyInput", "NonFiniteInput", "InvalidCoefficients")
PYTHON = Path(sys.executable).name
ENV = dict(os.environ, PIP_NO_INDEX="1", PIP_DISABLE_PIP_VERSION_CHECK="1",
           CARGO_NET_OFFLINE="true", GOPROXY="off", GOTOOLCHAIN="local", GOTELEMETRY="off",
           npm_config_offline="true", npm_config_audit="false", npm_config_update_notifier="false",
           PYTHONDONTWRITEBYTECODE="1")
ENV.pop("TEST_TS", None)


def run(directory, command, **extra):
    print(f"$ (cd {directory} && {command})", flush=True)
    env = {**ENV, **extra}
    args = shlex.split(command)
    # On Windows a program such as npm is npm.cmd, which only a PATHEXT search finds.
    args[0] = shutil.which(args[0], path=env.get("PATH")) or args[0]
    proc = subprocess.run(args, cwd=directory, text=True, capture_output=True, env=env)
    print(proc.stdout, proc.stderr, f"exit {proc.returncode}", sep="\n", flush=True)
    proc.check_returncode()
    return proc.stdout.strip()


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def hashes(path):
    return {str(f.relative_to(path)): sha(f) for f in sorted(path.rglob("*")) if f.is_file()}


def require(ok, what):
    if not ok:
        raise ValueError(what)


def check_manifest(directory, target):
    metadata = json.loads((directory / "manifest.json").read_text())
    require(metadata == dict(name=NAME, version=VERSION, target=target, license="MIT", vectors="CC0-1.0"),
            f"{target} package identity")
    require(sha(directory / "LICENSE") == sha(ROOT / "LICENSE"), f"{target} licence")
    require(sha(directory / "test_vectors.csv") == sha(HERE / "test_vectors.csv"), "vector copy")
    require("## Public API" in (directory / "README.md").read_text(), "API documentation")
    require(VERSION in (directory / "CHANGELOG.md").read_text(), "changelog")
    if target == "go":
        require((directory / "go.mod").read_text().splitlines()[0] == "module " + NAME, "module path")
        return
    if target == "typescript":
        native = json.loads((directory / "package.json").read_text())
    else:
        filename, key = ("Cargo.toml", "package") if target == "rust" else ("pyproject.toml", "project")
        native = tomllib.loads((directory / filename).read_text())[key]
    require((native["name"], native["version"]) == (NAME, VERSION), "native manifest")


def verify_output(output):
    counts = re.findall(r"E4 vectors (\d+)", output)
    require(counts == ["1000"], f"expected one complete vector run, saw {counts}")
    checks = {name: "E4 passed " + name in output for name in (*ERRORS, "boundary")}
    require(all(checks.values()), str(checks))
    return dict(pass_count=int(counts[0]), total=1000, unit="samples",
                errors={k: checks[k] for k in ERRORS}, boundary=checks["boundary"])


def exercise(target, directory, source_zip):
    check_manifest(directory, target)
    build = {
        "python": f"{PYTHON} -m pip wheel --no-index --no-build-isolation --no-deps --wheel-dir artifacts .",
        "typescript": "node build.mjs",
        "rust": "cargo build --offline --lib",
        "go": "go build ./...",
    }[target]
    if target == "python" and source_zip:
        build = (f"{PYTHON} -m zipfile -c algodown-sensor-core.zip sensor_core.py pyproject.toml "
                 "test_sensor.py test_vectors.csv manifest.json README.md LICENSE CHANGELOG.md")
    run(directory, build)
    details = dict(build_command=build, build_exit_code=0, working_directory=target)
    test = TARGETS[target][1]
    if target == "python" and source_zip:
        archive = directory / "algodown-sensor-core.zip"
        with zipfile.ZipFile(archive) as package:
            package.extractall(directory / "unpacked")
        test = f"{PYTHON} -B -m unittest -v test_sensor"
        output = run(directory / "unpacked", test)
        details.update(archive=archive.name, test_directory="unpacked")
    elif target == "python":
        wheel, = (directory / "artifacts").glob("*.whl")
        with zipfile.ZipFile(wheel) as archive:
            require(archive.read("sensor_core.py") == (directory / "sensor_core.py").read_bytes(),
                    "wheel differs from generated module")
            archive.extractall(directory / "unpacked")
        test_dir, = (directory / "unpacked").glob("*.data/data/share/" + NAME)
        test = f"{PYTHON} -B -m unittest -v test_sensor"
        output = run(test_dir, test, PYTHONPATH=str(directory / "unpacked"))
        details.update(wheel=wheel.name, test_directory=str(test_dir.relative_to(directory)),
                       pythonpath="unpacked")
    elif target == "typescript":
        source_test = "node --test sensor.test.mjs"
        verify_output(run(directory, source_test, TEST_TS="1"))
        pack = "npm pack --offline --ignore-scripts --silent"
        run(directory, pack)
        archive, = directory.glob("*.tgz")
        with tarfile.open(archive) as package:
            package.extractall(directory / "unpacked", filter="data")
        test = "node --test sensor.test.mjs"
        output = run(directory / "unpacked/package", test)
        details.update(source_test="TEST_TS=1 " + source_test, source_test_exit_code=0,
                       pack_command=pack, pack_exit_code=0, archive=archive.name,
                       test_directory="unpacked/package")
    else:
        output = run(directory, test)
    return dict(details, test_command=test, test_exit_code=0, **verify_output(output))


def cpu():
    if platform.system() == "Darwin":
        return run(ROOT, "sysctl -n machdep.cpu.brand_string")
    if Path("/proc/cpuinfo").exists():
        for line in Path("/proc/cpuinfo").read_text().splitlines():
            if line.startswith("model name"):
                return line.partition(":")[2].strip()
    return platform.processor() or platform.machine()


def verify(compiler, work, evidence, source_zip):
    work.mkdir(parents=True, exist_ok=False)
    reference = HERE / "test_vectors.csv"
    vectors(work / reference.name)
    require(sha(reference) == sha(work / reference.name), "vector regeneration differs")
    checked = HERE.parent / "generated/sensor_core"
    generate(compiler, work / "packages")
    expected = hashes(checked)
    require(expected == hashes(work / "packages"), "inspection copies differ from regeneration")
    print("Source packages match regeneration", len(expected), "files")
    versions = {name: run(ROOT, command) for name, command in (
        ("node", "node --version"), ("npm", "npm --version"), ("go", "go version"),
        ("rustc", "rustc --version"), ("cargo", "cargo --version"))}
    versions["python"] = sys.version
    if not source_zip:
        versions.update(setuptools=version("setuptools"), pip=version("pip"))
    report = dict(name=NAME, version=VERSION, seed=SEED, date=date.today().isoformat(),
                  commit_sha=run(ROOT, "git rev-parse HEAD"), source_state="working tree, see file hashes",
                  compiler_sha256=sha(compiler), spec_sha256=sha(SPEC), vector_sha256=sha(reference),
                  os=platform.platform(), cpu_model=cpu(), versions=versions,
                  absolute_tolerance=1e-9, alerts="exact", initial_ewma=0.0,
                  reproduction_command=(f"PYTHON={PYTHON} sh algodown/tests/flagship.sh" +
                                        (" --source-zip" if source_zip else "")), package_files=expected,
                  targets={})
    for target in TARGETS:
        report["targets"][target] = exercise(target, work / "packages" / target, source_zip)
    evidence.parent.mkdir(parents=True, exist_ok=True)
    evidence.write_text(json.dumps(report, indent=2) + "\n")
    print("Verified", list(report["targets"]), evidence)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", required=True, type=Path)
    parser.add_argument("--source-zip", action="store_true", help="build a Python source zip without pip")
    parser.add_argument("--work", type=Path)
    parser.add_argument("--evidence", type=Path, default=ROOT / "docs/examples/flagship/sensor_core/results.json")
    args = parser.parse_args()
    if args.work:
        verify(args.compiler.resolve(), args.work.resolve(), args.evidence, args.source_zip)
    else:
        with tempfile.TemporaryDirectory() as temp:
            verify(args.compiler.resolve(), Path(temp) / "build", args.evidence, args.source_zip)
