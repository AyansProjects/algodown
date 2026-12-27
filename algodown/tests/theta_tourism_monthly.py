"""Reproduce E3 from a verified Tourism Monthly subset, offline. MIT."""
import argparse
import csv
from datetime import date
import hashlib
from itertools import combinations
import json
import math
import os
from pathlib import Path
import platform
import shlex
import statistics
import subprocess
import sys
import tempfile
from time import perf_counter

ROOT = Path(__file__).resolve().parents[2]
NAME = "theta_tourism_monthly"
DATA = ROOT / "docs/examples/flagship" / NAME
CSV = DATA / "tourism_monthly_50.csv"
SUBSET_SHA256 = "66ae403e82b28e0afcf10f5fdfe84900332c3524c174125a25f0698bae713dac"
SPEC = DATA.with_suffix(".md")
INSPECTION = DATA.parent / "generated" / NAME
TARGETS = ("python", "go", "javascript")
HORIZON, PERIOD = 24, 12
REL, ABS = 1e-6, 1e-9


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def subset(path):
    series = {}
    with path.open(encoding="ascii", newline="") as src:
        reader = csv.reader(src, strict=True)
        require(next(reader, []) == ["series_name", "month_index", "value", "is_test"],
                "unexpected header")
        for name, index, value, flag in reader:
            require(name.isprintable() and len(name.split()) == 1 and name.strip() == name
                    and "," not in name, "invalid series name")
            rows = series.setdefault(name, [])
            require(name == next(reversed(series)) and index == str(len(rows) + 1),
                    f"out of order or missing month in {name}")
            require(math.isfinite(float(value)) and "_" not in value, "invalid observation")
            rows.append((value, flag))
    require(len(series) == 50 and list(series) == sorted(series), "expected 50 sorted names")
    training, test = {}, {}
    for name, rows in series.items():
        n = len(rows) - HORIZON
        require(n >= 96 and [flag for _, flag in rows] == ["0"]*n + ["1"]*HORIZON,
                f"incorrect split in {name}")
        training[name] = [v for v, _ in rows[:n]]
        test[name] = [float(v) for v, _ in rows[n:]]
    return training, test


def forecasts(raw, names):
    lines = raw.decode("ascii").splitlines()
    require(len(lines) == len(names) * HORIZON, "wrong forecast count")
    result = {}
    for i, name in enumerate(names):
        values = []
        for h in range(1, HORIZON + 1):
            label, step, value = lines[i * HORIZON + h - 1].split()
            require((label, step) == (name, str(h)), f"expected {name} horizon {h}")
            require(math.isfinite(float(value)), f"nonfinite forecast for {name} at {h}")
            values.append(float(value))
        result[name] = values
    return result


def score(training, test, predictions):
    smape, mase = [], []
    for name, actual in test.items():
        y = list(map(float, training[name]))
        scale = statistics.mean(abs(a-b) for a, b in zip(y[PERIOD:], y))
        require(scale > 0, f"undefined seasonal MASE for {name}")
        errors, percentages = [], []
        for a, p in zip(actual, predictions[name], strict=True):
            error = abs(a - p)
            denom = abs(a) + abs(p)
            errors.append(error)
            percentages.append(200 * error / denom if denom else 0.0)
        smape.append(statistics.mean(percentages))
        mase.append(statistics.mean(errors) / scale)
    return {"mean_smape_percent": statistics.mean(smape), "median_mase": statistics.median(mase)}


def compare(left, right):
    maximum = 0.0
    for name in left:
        for h, (a, b) in enumerate(zip(left[name], right[name], strict=True), 1):
            require(math.isclose(a, b, rel_tol=REL, abs_tol=ABS),
                    f"disagreement at {name} horizon {h}: {a} versus {b}")
            maximum = max(maximum, abs(a-b))
    return maximum


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def hashes(folder):
    return {f.relative_to(folder).as_posix(): sha(f)
            for f in sorted(folder.rglob("*")) if f.is_file()}


def run(args, cwd=ROOT):
    env = dict(os.environ, GOPROXY="off", GOTOOLCHAIN="local", GOTELEMETRY="off", LC_ALL="C")
    for key in ("ALGODOWN_PACK_DIR", "ALGODOWN_EXTERNAL_PACK_DIR"):
        env.pop(key, None)
    print("$", shlex.join(map(str, args)), flush=True)
    start = perf_counter()
    proc = subprocess.run(args, cwd=cwd, env=env, stdout=subprocess.PIPE, timeout=600)
    elapsed = perf_counter() - start
    print("exit", proc.returncode, flush=True)
    proc.check_returncode()
    return proc.stdout, elapsed


def version(*args):
    return run(args)[0].decode().splitlines()[0]


def cpu():
    if sys.platform == "darwin":
        return version("sysctl", "-n", "machdep.cpu.brand_string")
    if Path("/proc/cpuinfo").exists():
        for line in Path("/proc/cpuinfo").read_text().splitlines():
            if line.startswith("model name"):
                return line.partition(":")[2].strip()
    return platform.processor() or platform.machine()


def verify(work):
    require(sha(CSV) == SUBSET_SHA256, "CSV differs from the verified Tourism Monthly subset")
    training, test = subset(CSV)
    payload = "".join(",".join([name, *values]) + "\n"
                      for name, values in training.items()).encode("ascii")
    tool = work / "tool"
    compiler = tool / "algodown"
    run(["sh", "algodown/build.sh", "compiler", tool])
    run(["sh", "algodown/build.sh", "generators", tool / "packs", *TARGETS])
    run([compiler, "check", SPEC])
    generated = work / "generated"
    for target in TARGETS:
        run([compiler, "build", SPEC, "--target", target, "-o", generated / target])
    sources = hashes(generated)
    require(sources == hashes(INSPECTION), "generated files differ from inspection copies")
    for name in sources:
        if name.endswith((".py", ".go", ".js")):
            require(SPEC.name in (generated / name).read_text().splitlines()[0],
                    f"missing source header in {name}")
    run(["go", "build", "-o", NAME, "."], generated / "go")
    commands = {"python": [sys.executable, "-B", NAME + ".py"],
                "go": ["./" + NAME], "javascript": ["node", NAME + ".js"]}
    results, outputs = {}, {}
    for target, command in commands.items():
        folder = generated / target
        (folder / "training.csv").write_bytes(payload)
        raw, elapsed = run(command, folder)
        outputs[target] = forecasts(raw, training)
        metrics = score(training, test, outputs[target])
        results[target] = dict(metrics, runtime_seconds=elapsed, exit_code=0,
                               forecast_count=sum(map(len, outputs[target].values())),
                               stdout_sha256=hashlib.sha256(raw).hexdigest())
        print(target, metrics, "seconds", elapsed)
    differences = {f"{a}-{b}": compare(outputs[a], outputs[b])
                   for a, b in combinations(TARGETS, 2)}
    return {
        "example": NAME, "date": date.today().isoformat(),
        "commit_sha": version("git", "rev-parse", "HEAD") if (ROOT / ".git").exists() else None,
        "source_state": "working tree, HEAD alone does not identify these inputs",
        "compiler_version": "0.1.0-alpha.1 candidate (release plan, untagged local build)",
        "compiler_sha256": sha(compiler), "pack_sha256": hashes(tool / "packs"),
        "spec_sha256": sha(SPEC), "generated_sha256": sources,
        "scripts_sha256": {p.name: sha(p) for p in (DATA / "fetch_data.py", Path(__file__))},
        "os": platform.platform(), "architecture": platform.machine(), "cpu_model": cpu(),
        "toolchain_versions": {"c": version(os.environ.get("CC", "cc"), "--version"),
                               "python": sys.version, "go": version("go", "version"),
                               "javascript": version("node", "--version")},
        "reproduction_command": "python3 -B algodown/tests/theta_tourism_monthly.py",
        "doi": "10.5281/zenodo.4656096", "md5": "7b9a152b2736aff87bb5155f6a650693",
        "archive": "tourism_monthly_dataset.zip", "licence": "CC-BY-4.0",
        "selection_rule": "First 50 names in ASCII order with at least 120 months each",
        "horizon_months": HORIZON, "seasonal_period": PERIOD,
        "method": "Theta(0,2), multiplicative seasons, first-value SES, minimum one-step SSE over 0.01 to 0.99 by 0.01",
        "metrics": {"smape": "Mean of series means of 200 * |y-p| / (|y|+|p|), 0 for 0/0",
                    "mase": "Median series MAE divided within each series by its training mean absolute lag-12 change"},
        "subset_sha256": sha(CSV), "training_sha256": hashlib.sha256(payload).hexdigest(),
        "selected_series": list(training), "training_lengths": {k: len(v) for k, v in training.items()},
        "split_rule": "Train once on all but the last 24 months per series. Hold out the last 24.",
        "timing": "One process including startup, file input and stdout, excluding build and scoring",
        "targets": results, "pairwise_max_abs_difference": differences,
        "max_abs_cross_target_difference": max(differences.values()),
        "pointwise_tolerance": {"relative": REL, "absolute": ABS}, "passed": True,
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--evidence", type=Path, default=DATA / "results.json")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="algodown E3 ") as folder:
        report = verify(Path(folder))
    encoded = json.dumps(report, indent=2, allow_nan=False) + "\n"
    options.evidence.parent.mkdir(parents=True, exist_ok=True)
    options.evidence.write_text(encoded, encoding="utf-8")
    print("Passed. Maximum target difference", report["max_abs_cross_target_difference"])
