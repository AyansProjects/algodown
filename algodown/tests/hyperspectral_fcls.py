"""Reproduce the E2 synthetic FCLS experiment on the current checkout. MIT."""
import argparse
from datetime import date
import hashlib
from io import BytesIO
from itertools import combinations
import json
import math
import os
from pathlib import Path
import platform
import shlex
import shutil
import subprocess
import sys
import tempfile
from time import perf_counter

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
NAME = "hyperspectral_fcls"
DATA = ROOT / "docs/examples/flagship" / NAME
SPEC = DATA.with_suffix(".md")
INSPECTION = DATA.parent / "generated" / NAME
TARGETS = ("python", "matlab", "c")
FILES = ("endmembers.csv", "pixels.csv", "true_abundances.csv", "metadata.json")
LIMITS = {"abundance_rmse": 0.05, "mean_spectral_angle_rad": 0.05,
          "max_abs_sum_error": 1e-6, "minimum_abundance": -1e-9,
          "max_abs_cross_target_difference": 1e-6}
CC = os.environ.get("CC", "cc")
PYTHON = Path(sys.executable).name
ENV = dict(os.environ, LC_ALL="C", OPENBLAS_NUM_THREADS="1", OMP_NUM_THREADS="1",
           VECLIB_MAXIMUM_THREADS="1", PYTHONDONTWRITEBYTECODE="1")
for key in ("ALGODOWN_PACK_DIR", "ALGODOWN_EXTERNAL_PACK_DIR"):
    ENV.pop(key, None)


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def hashes(directory):
    return {f.relative_to(directory).as_posix(): sha(f)
            for f in sorted(directory.rglob("*")) if f.is_file()}


def run(args, cwd=ROOT):
    print("$", shlex.join(map(str, args)), flush=True)
    start = perf_counter()
    proc = subprocess.run(args, cwd=cwd, env=ENV, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, timeout=1800)
    seconds = perf_counter() - start
    if proc.stderr:
        print(proc.stderr.decode(errors="replace"), file=sys.stderr)
    print("exit", proc.returncode, flush=True)
    proc.check_returncode()
    return proc.stdout, seconds


def version(*args):
    return run(args)[0].decode().splitlines()[0]


def machine():
    if sys.platform == "darwin":
        return version("sysctl", "-n", "machdep.cpu.brand_string")
    if Path("/proc/cpuinfo").exists():
        for line in Path("/proc/cpuinfo").read_text().splitlines():
            if line.startswith("model name"):
                return line.partition(":")[2].strip()
    return platform.processor() or platform.machine()


def matrix(source, shape, delimiter=None):
    values = np.loadtxt(source, dtype=np.float64, delimiter=delimiter, comments=None)
    require(values.shape == shape, f"expected {shape}, got {values.shape}")
    require(np.isfinite(values).all(), "non-finite input or result")
    return values


def dataset(work):
    run([sys.executable, "-B", DATA / "generate_data.py", work / "scene"])
    scene = work / "scene"
    expected = hashes(scene)
    require(sorted(expected) == sorted(FILES), "unexpected files in the synthetic scene")
    require(expected["metadata.json"] == sha(DATA / "metadata.json"), "synthetic scene differs on regeneration")
    meta = json.loads((DATA / "metadata.json").read_text())
    require((meta["seed"], meta["rows"], meta["columns"], meta["bands"],
             meta["endmembers"], meta["pixels"], meta["snr_db"]) ==
            (20261212, 50, 40, 60, 4, 2000, 30), "wrong scene parameters")
    require(meta["dirichlet"] == [1.0] * 4 and meta["license"] == "CC0-1.0",
            "wrong concentration or data licence")
    require(meta["csv_sha256"] == {p: expected[p] for p in FILES[:3]}, "metadata hash mismatch")
    e = matrix(scene / FILES[0], (60, 4), ",")
    y = matrix(scene / FILES[1], (2000, 60), ",")
    truth = matrix(scene / FILES[2], (2000, 4), ",")
    require(truth.min() >= 0 and np.max(np.abs(truth.sum(axis=1)-1)) < 1e-12,
            "ground truth outside the simplex")
    clean = truth @ e.T
    snr = float(10 * np.log10(np.sum(clean**2) / np.sum((y-clean)**2)))
    require(math.isclose(snr, 30.0, rel_tol=0, abs_tol=1e-10), f"unexpected SNR {snr}")
    return expected, e, y, truth, snr


def metrics(values, e, y, truth):
    reconstructed = values @ e.T
    denominator = np.linalg.norm(y, axis=1) * np.linalg.norm(reconstructed, axis=1)
    require((denominator > 0).all(), "undefined spectral angle")
    cosine = np.sum(y * reconstructed, axis=1) / denominator
    angles = np.arccos(np.clip(cosine, -1.0, 1.0))
    sums = values.sum(axis=1)
    result = {
        "abundance_rmse": float(np.sqrt(np.mean((values - truth)**2))),
        "mean_spectral_angle_rad": float(np.mean(angles)),
        "sum_min": float(sums.min()), "sum_max": float(sums.max()),
        "max_abs_sum_error": float(np.max(np.abs(sums - 1.0))),
        "minimum_abundance": float(values.min()),
    }
    require(all(math.isfinite(x) for x in result.values()), "invalid metrics")
    return result


def check_scores(scores):
    for key in ("abundance_rmse", "mean_spectral_angle_rad", "max_abs_sum_error"):
        require(scores[key] <= LIMITS[key], f"{key} exceeds limit: {scores[key]}")
    require(scores["minimum_abundance"] >= LIMITS["minimum_abundance"],
            f"negative abundance: {scores['minimum_abundance']}")


def verify(work):
    tool = work / "tool"
    compiler = tool / "algodown"
    run(["sh", "algodown/build.sh", "compiler", tool])
    run(["sh", "algodown/build.sh", "generators", tool / "packs", *TARGETS])
    run([compiler, "check", SPEC])
    scene_hashes, e, y, truth, snr = dataset(work)
    generated = work / "generated"
    for target in TARGETS:
        run([compiler, "build", SPEC, "--target", target, "-o", generated / target])
    sources = hashes(generated)
    require(sources == hashes(INSPECTION), "generated source differs from inspection copies")
    for name in sources:
        require(SPEC.name in (generated / name).read_text().splitlines()[0],
                f"missing source header in {name}")
    print("Regenerated all scene and source files byte for byte. Measured SNR", snr, flush=True)

    compile_c = [CC, "-std=c11", "-O1", "-fwrapv", "-ffp-contract=off",
                 NAME + ".c", "mdc.c", "-lm", "-o", NAME]
    run(compile_c, generated / "c")
    commands = {"python": [sys.executable, "-B", NAME + ".py"],
                "matlab": ["octave-cli", "--no-init-file", "--no-history", "--quiet", "main.m"],
                "c": ["./" + NAME], "numpy": [sys.executable, "-B", "baseline_numpy.py"]}
    (generated / "numpy").mkdir()
    shutil.copyfile(DATA / "baseline_numpy.py", generated / "numpy/baseline_numpy.py")
    outputs, results = {}, {}
    for key, command in commands.items():
        folder = generated / key
        for filename in FILES[:2]:
            shutil.copyfile(work / "scene" / filename, folder / filename)
        # Only the scorer reads the ground truth. Time the entire child process.
        raw, elapsed = run(command, folder)
        values = matrix(BytesIO(raw), (2000, 4))
        scores = metrics(values, e, y, truth)
        print(key, scores, "seconds", elapsed, flush=True)
        check_scores(scores)
        outputs[key] = values
        results[key] = dict(scores, runtime_seconds=elapsed, exit_code=0,
                            command=shlex.join([PYTHON, *command[1:]] if command[0] == sys.executable else command),
                            stdout_sha256=hashlib.sha256(raw).hexdigest())
    differences = {f"{a}-{b}": float(np.max(np.abs(outputs[a]-outputs[b])))
                   for a, b in combinations(TARGETS, 2)}
    maximum = max(differences.values())
    require(maximum <= LIMITS["max_abs_cross_target_difference"], str(differences))
    baseline_diff = {t: float(np.max(np.abs(outputs[t]-outputs["numpy"]))) for t in TARGETS}
    require(max(baseline_diff.values()) <= LIMITS["max_abs_cross_target_difference"],
            f"NumPy disagreement: {baseline_diff}")

    head = version("git", "rev-parse", "HEAD") if (ROOT / ".git").exists() else None
    return {
        "example": NAME, "date": date.today().isoformat(), "commit_sha": head,
        "source_state": "working tree, HEAD alone does not identify these inputs",
        "compiler_version": "0.1.0-alpha.1 candidate (release plan, untagged local build)",
        "compiler_sha256": sha(compiler), "pack_sha256": hashes(tool / "packs"),
        "spec_sha256": sha(SPEC), "generated_sha256": sources,
        "scripts_sha256": {p.name: sha(p) for p in
                            [DATA / "generate_data.py", DATA / "baseline_numpy.py", Path(__file__)]},
        "os": platform.platform(), "architecture": platform.machine(), "cpu_model": machine(),
        "toolchain_versions": {"c": version(CC, "--version"), "python": sys.version,
                               "matlab": version("octave-cli", "--version"), "numpy": np.__version__},
        "reproduction_command": f"{PYTHON} -B algodown/tests/hyperspectral_fcls.py",
        "c_build_command": shlex.join(compile_c),
        "dataset_sha256": scene_hashes, "regeneration_byte_identical": True,
        "dataset": {"origin": "synthetic", "license": "CC0-1.0", "seed": 20261212,
                    "bands": 60, "endmembers": 4, "pixels": 2000, "rows": 50, "columns": 40,
                    "dirichlet": [1.0]*4, "snr_db": 30, "measured_snr_db": snr},
        "solver": {"algorithm": "projected gradient descent", "projection": "Euclidean unit simplex",
                   "iterations": 500, "early_stopping": False, "initial_abundance": [0.25]*4,
                   "step_formula": "1 / ||E||_F^2", "step_size": float(1/np.sum(e*e))},
        "timing": "One wall-clock run per process including startup, CSV input and stdout, excluding build and scoring",
        "limits": LIMITS, "targets": {key: results[key] for key in TARGETS},
        "baseline_numpy": results["numpy"], "max_abs_difference_vs_numpy": baseline_diff,
        "pairwise_max_abs_difference": differences, "max_abs_cross_target_difference": maximum,
        "passed": True,
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--evidence", type=Path, default=DATA / "results.json")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="algodown E2 ") as folder:
        report = verify(Path(folder))
    encoded = json.dumps(report, indent=2, allow_nan=False) + "\n"
    options.evidence.parent.mkdir(parents=True, exist_ok=True)
    options.evidence.write_text(encoded, encoding="utf-8")
    print("Passed. Maximum target difference", report["max_abs_cross_target_difference"])
