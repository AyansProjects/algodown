"""Run the conformance fixtures on every target that has its tools here, and write what happened.

    python3 algodown/tests/conformance_report.py --compiler algodown/build/algodown --output conformance.json
    python3 algodown/tests/conformance_report.py --matrix conformance.json --output docs/targets-matrix.md

The first form runs `algodown run` on each fixture, compares its output and error line with the written answers, and
exits 1 if one differs. A target whose tools are missing is recorded as not run, never as passed. The second form
writes the feature table from such a report. Do not edit either file by hand.
"""
import argparse
import concurrent.futures
import datetime
import json
import os
import pathlib
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import threading

ROOT = pathlib.Path(__file__).resolve().parents[2]
TIER1 = "c go java javascript matlab python rust typescript".split()
EXPERIMENTAL = "asm glsl hlsl".split()
# Asks each toolchain for its version. The first program found is the one asked.
VERSIONS = {
    "c": [["cc", "--version"], ["gcc", "--version"], ["clang", "--version"], ["cl"]],
    "cpp": [["c++", "--version"], ["g++", "--version"], ["clang++", "--version"], ["cl"]],
    "python": [["python3", "--version"], ["python", "--version"]], "bash": [["bash", "--version"]],
    "javascript": [["node", "--version"]], "typescript": [["node", "--version"]], "go": [["go", "version"]],
    "rust": [["rustc", "--version"]], "ruby": [["ruby", "--version"]], "lua": [["lua", "-v"]],
    "java": [["java", "-version"]], "csharp": [["dotnet", "--version"]], "kotlin": [["kotlinc", "-version"]],
    "swift": [["swiftc", "--version"]], "scala": [["scala", "version"]], "dart": [["dart", "--version"]],
    "php": [["php", "--version"]], "perl": [["perl", "-e", "print qq(Perl $^V)"]], "julia": [["julia", "--version"]],
    "powershell": [["pwsh", "--version"]], "zig": [["zig", "version"]], "r": [["Rscript", "--version"]],
    "matlab": [["octave", "--version"], ["matlab", "-batch", "disp(version)"]], "gdscript": [["godot", "--version"]],
    "mojo": [["mojo", "--version"]], "objc": [["clang", "--version"]],
}
# What each fixture covers, for the feature table.
FEATURES = {
    "basics": "Classes, records, enums and collections", "control_flow": "Conditions, loops, `match` and `try`",
    "edge_cases": "Overflow, slices and boundary values", "elementary_functions": "Elementary maths functions",
    "evaluation_order": "Left-to-right evaluation", "float_printing": "Shortest exact float printing",
    "floating_point": "IEEE float arithmetic", "fuzz_findings": "Nested expressions and side effects",
    "generic_calls_and_operators": "Generic functions and operators", "input_output": "Input, arguments and text files",
    "linked_structures": "Object references and interfaces", "native_code": "`## Native:` code",
    "nested_lists": "Nested collections", "number_functions": "Rounding and integer functions",
    "numbers_from_text": "Numbers from text", "range_limits": "`range` at the integer limits",
    "positions": "Positions in English steps", "range_loops": "`range` loops", "regressions": "Strings, sorting and formatting", "scopes": "Names and scopes",
    "tensor_edges": "Vectors and matrices", "try_and_constants": "Errors and constants",
    "flow": "Optional values and tuples", "gpu": "Pure numeric functions", "parallel": "Parallel integer reductions",
}


# A MATLAB Home license prints this before the program's own output. It is removed, and the report says so.
NOTICE = re.compile(rb"\A\n?\tHome License[^\n]*\n\t[^\n]*\n\n")


# `algodown run` doesn't take a spec for the numeric generators. Its C or C++ is compiled and run directly.
BUILT_ONLY = ("parallel",)
COMPILE = {("c", "nt"): "cl /nologo /std:c11 /O1 /fp:precise /utf-8 /w /Fe:program.exe".split(),
           ("cpp", "nt"): "cl /nologo /std:c++20 /EHsc /O1 /fp:precise /utf-8 /bigobj /w /Fe:program.exe".split(),
           ("c", "posix"): "cc -std=c11 -O1 -fwrapv -ffp-contract=off -w -o program.exe".split(),
           ("cpp", "posix"): "c++ -std=c++20 -O1 -fwrapv -ffp-contract=off -w -o program.exe".split()}


def tier(target):
    return "1" if target in TIER1 else "experimental" if target in EXPERIMENTAL else "2"


def call(command, **options):
    """The program and its children end together, so one that hangs can't block the report."""
    return subprocess.run(command, capture_output=True, timeout=600, **options)


def version(target):
    chosen = [[os.environ["PYTHON"], "--version"]] if target == "python" and os.environ.get("PYTHON") else []
    for command in chosen + VERSIONS.get(target, []):
        program = shutil.which(command[0])
        if program:
            try:
                result = call([program, *command[1:]], stdin=subprocess.DEVNULL)
            except (OSError, subprocess.TimeoutExpired):
                continue
            lines = [line.strip() for line in (result.stdout + result.stderr).decode("utf-8", "replace").splitlines()]
            lines = [line for line in lines if any(c.isdigit() for c in line)]
            if lines:
                return lines[0]
    return None


def with_cl(target):
    """`algodown run --target cpp` doesn't use Visual Studio's cl.exe. Without another compiler, use it directly."""
    return target == "cpp" and os.name == "nt" and shutil.which("cl") and not any(
        shutil.which(name) for name in ("c++", "clang++", "g++"))


def lines_of(data):
    return data.replace(b"\r\n", b"\n")


def one(compiler, fixture, target, work):
    """`passed`, `unsupported` (rejected with a diagnostic), `no tools`, or what went wrong."""
    stem = fixture.with_suffix("")
    folder = pathlib.Path(work, target, fixture.stem)
    folder.mkdir(parents=True)
    built = call([compiler, "build", str(fixture), "--target", target, "-o", str(folder / "build")])
    if built.returncode:
        text = built.stderr.decode("utf-8", "replace")
        if f"generator '{target}' is not installed" in text:
            return "its pack is missing. Set ALGODOWN_PACK_DIR to the folder with the packs"
        return "unsupported" if "error:" in text else "build stopped: " + text[:200]
    if target in EXPERIMENTAL:
        return "generated"
    expected = stem.with_suffix(".txt")
    if not expected.exists():
        return "no answer"
    arguments = stem.with_suffix(".args")
    words = arguments.read_text("utf-8").splitlines() if arguments.exists() else []
    given = stem.with_suffix(".in")
    command = [compiler, "run", str(fixture), "--target", target, "-o", str(folder / "run")]
    command += ["--", *words] if words else []
    if with_cl(target) or stem.name in BUILT_ONLY:
        tool = COMPILE.get((target, os.name))
        if not tool or not shutil.which(tool[0]):
            return "no tools"
        made = call([*tool, *(p.name for p in (folder / "build").glob("*.c*")),
                     *(["-lm"] if os.name == "posix" else [])], cwd=folder / "build")
        if made.returncode:
            return f"{tool[0]} failed. " + (made.stdout + made.stderr).decode("utf-8", "replace")[-200:]
        command = [str(folder / "build" / "program.exe"), *words]
    result = call(command, input=given.read_bytes() if given.exists() else b"", cwd=folder)
    errors = lines_of(result.stderr).decode("utf-8", "replace")
    if "can't run " in errors and (" on PATH" in errors or "needs " in errors or "install" in errors):
        return "no tools"
    stops = stem.with_suffix(".err")
    printed = lines_of(result.stdout)
    if target == "matlab":
        printed = NOTICE.sub(b"", printed)
    if printed != lines_of(expected.read_bytes()):
        return "output differs. " + errors[:200]
    if stops.exists():
        if not result.returncode or stops.read_text("utf-8").strip() not in errors.split("\n"):
            return f"should stop with: {stops.read_text('utf-8').strip()}"
    elif result.returncode:
        return f"stopped with status {result.returncode}. " + errors[:200]
    return "passed"


def report(options):
    compiler = str(pathlib.Path(options.compiler).resolve())
    everything = (ROOT / "algodown/built-targets.txt").read_text().split()
    targets = options.target or everything
    fixtures = sorted((ROOT / "algodown/conformance").glob("*.md"))
    fixtures += [ROOT / "algodown/tests" / f"{name}.md" for name in ("flow", "gpu", "parallel")]
    heavy = {name: threading.Lock() for name in ("matlab", "kotlin", "scala")}   # one at a time each
    with tempfile.TemporaryDirectory(prefix="algodown-report-", ignore_cleanup_errors=True) as work:
        def job(pair):
            result = attempt(pair)
            if result not in ("passed", "unsupported", "generated"):
                print(f"{pair[0]} {pair[1].stem}: {result}", file=sys.stderr, flush=True)
            return result

        def attempt(pair):
            target, fixture = pair
            try:
                if target in heavy:
                    with heavy[target]:
                        return one(compiler, fixture, target, work)
                return one(compiler, fixture, target, work)
            except subprocess.TimeoutExpired:
                return "no answer within 10 minutes"
        pairs = [(t, f) for f in fixtures for t in targets]
        with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
            results = dict(zip(pairs, pool.map(job, pairs)))
    rows = []
    for target in targets:
        cases = {f.stem: results[target, f] for f in fixtures}
        failed = {n: r for n, r in cases.items() if r not in ("passed", "unsupported", "no tools", "generated")}
        ran = [n for n, r in cases.items() if r == "passed" or n in failed]
        rows.append({"target": target, "tier": tier(target), "fixture_count": len(ran),
                     "pass_count": len(ran) - len(failed), "fail_count": len(failed), "date": str(datetime.date.today()),
                     "status": "generated only" if target in EXPERIMENTAL else "ran" if ran else "not run",
                     "toolchain": version(target) if ran else None, "os": platform.platform(),
                     "architecture": platform.machine(), "ci_run_url": options.ci_url, "cases": cases})
        if target == "matlab" and ran:
            rows[-1]["note"] = "MATLAB's Home license notice, if printed, was removed before comparing."
        if with_cl(target) and ran:
            rows[-1]["note"] = "Built directly with cl.exe /std:c++20. `algodown run` needs c++, clang++ or g++."
    if options.target and pathlib.Path(options.output).exists():
        fresh = {row["target"]: row for row in rows}
        earlier = json.loads(pathlib.Path(options.output).read_text("utf-8"))["targets"]
        rows = [fresh.pop(row["target"], row) for row in earlier] + list(fresh.values())
    data = {"generated_by": "algodown/tests/conformance_report.py", "date": str(datetime.date.today()),
            "scope": "public CI" if options.ci_url else "local run, not public CI", "targets": rows}
    with open(options.output, "w", encoding="utf-8", newline="\n") as stream:
        json.dump(data, stream, indent=1, ensure_ascii=False)
        stream.write("\n")
    for row in rows:
        print(f"{row['target']:11} {row['status']:14} passed {row['pass_count']}, failed {row['fail_count']}")
        for name, result in row["cases"].items():
            if row["fail_count"] and result not in ("passed", "unsupported", "no tools"):
                print(f"            {name}: {result}")
    return any(row["fail_count"] for row in rows)


def matrix(options):
    data = json.loads(pathlib.Path(options.matrix).read_text("utf-8"))
    rows = {row["target"]: row for row in data["targets"]}
    everything = (ROOT / "algodown/built-targets.txt").read_text().split()
    if sorted(rows) != sorted(everything):
        sys.exit("The table needs a report of every target.")
    idle = [t for t in everything if rows[t]["status"] == "not run"]

    def cell(target, name):
        result = rows[target]["cases"][name]
        if result == "unsupported":
            return "unsupported"
        return "experimental" if target in EXPERIMENTAL else "supported"
    out = [f"Generated by [`conformance_report.py`](../algodown/tests/conformance_report.py), {data['date']}, "
           f"{data['scope']}. Do not edit it by hand.", "",
           "**supported**: the target accepts the feature's fixture. **unsupported**: the compiler rejects it with a "
           "message. **experimental**: code is generated, and running it is not claimed.", ""]
    if idle:
        out += [f"Not run in this report, because their tools were missing: {', '.join(f'`{t}`' for t in idle)}. "
                "See the [known issues](known-issues.md).", ""]
    problems = [(t, n) for t in everything for n, r in rows[t]["cases"].items()
                if r not in ("passed", "unsupported", "no tools", "generated")]
    if problems:
        out += ["Fixtures that did not pass in this report: "
                + ", ".join(f"`{n}` on `{t}`" for t, n in problems)
                + ". The [known issues](known-issues.md) explain them.", ""]
    names = list(rows[everything[0]]["cases"])
    for label, chosen in (("Tier 1", "1"), ("Tier 2", "2"), ("Experimental", "experimental")):
        columns = [t for t in everything if tier(t) == chosen]
        for start in range(0, len(columns), 9):
            part = columns[start:start + 9]
            out += [f"### {label}" + (" (continued)" if start else ""), "",
                    "| Feature | " + " | ".join(f"`{t}`" for t in part) + " |", "|---" * (len(part) + 1) + "|"]
            out += [f"| {FEATURES[n]} | " + " | ".join(cell(t, n) for t in part) + " |" for n in names]
            out.append("")
    page = pathlib.Path(options.output)
    before, start, rest = page.read_text("utf-8").partition("<!-- matrix: start -->\n")
    _, end, after = rest.partition("<!-- matrix: end -->")
    if not start or not end:
        sys.exit(f"{page} has no matrix markers.")
    page.write_bytes((before + start + "\n".join(out).strip("\n") + "\n" + end + after).encode())
    return 0


parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument("--compiler")
parser.add_argument("--matrix", help="write the feature table from this report into the page given by --output")
parser.add_argument("--output", required=True)
parser.add_argument("--target", nargs="+", help="only these targets; other rows of an existing report stay")
parser.add_argument("--ci-url", help="the public CI run this report comes from")
parser.add_argument("--jobs", type=int, default=max(2, (os.cpu_count() or 4) // 2))
chosen = parser.parse_args()
if not chosen.matrix and not chosen.compiler:
    parser.error("give --compiler or --matrix")
sys.exit(matrix(chosen) if chosen.matrix else report(chosen))
