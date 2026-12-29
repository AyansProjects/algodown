"""Source 0.2 checks. Build the compiler and the selected packs first.

python3 -B algodown/tests/v02.py [TARGET ...]     (default: c python javascript)
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

import v02_cases

ROOT = Path(__file__).resolve().parents[2]
EXAMPLES = ROOT / "docs/examples/v02"
FIXTURES = ROOT / "algodown/tests/v02"
GUIDE = ROOT / "docs/algodown-0.2.md"
SCHEMA = json.loads((ROOT / "algodown/schema/test-results-v1.schema.json").read_text(encoding="utf-8"))
COMPILER = Path(os.environ.get("ALGODOWN_COMPILER", ROOT / "algodown/build" /
                              ("algodown.exe" if os.name == "nt" else "algodown"))).resolve()
HEADER = "---\nproject: probe\nalgodown: 0.2\n---\n\n"
ONE = v02_cases.ONE
HALF = v02_cases.HALF


def conforms(value, schema, where="report"):
    """The part of JSON Schema that the results schema uses."""
    kinds = {"object": dict, "array": list, "string": str, "integer": int, "boolean": bool, "null": type(None)}
    if "const" in schema:
        assert value == schema["const"], (where, value)
    if "enum" in schema:
        assert value in schema["enum"], (where, value)
    if "type" in schema:
        names = schema["type"] if isinstance(schema["type"], list) else [schema["type"]]
        assert any(isinstance(value, kinds[n]) and (n != "integer" or not isinstance(value, bool)) for n in names), (where, value)
    if isinstance(value, dict):
        assert set(schema["required"]) <= set(value) <= set(schema["properties"]), (where, sorted(value))
        for name, item in value.items():
            conforms(item, schema["properties"][name], f"{where}.{name}")
    if isinstance(value, list):
        for i, item in enumerate(value):
            conforms(item, schema["items"], f"{where}[{i}]")


class Checks:
    def __init__(self, work, targets):
        self.work, self.targets = work, targets
        self.path, self.out = work / "probe.md", work / "generated"

    def write(self, body, header=HEADER, name="probe.md"):
        (self.work / name).write_bytes((header + body).encode("utf-8"))

    def invoke(self, *args, fail=False, contains=None):
        run = subprocess.run([COMPILER, *args], cwd=self.work, capture_output=True, encoding="utf-8", errors="replace")
        detail = f"{args}\n{run.stdout}\n{run.stderr}"
        if run.returncode != (1 if fail else 0) or (contains and contains not in run.stdout + run.stderr):
            raise AssertionError(detail)
        return run.stdout

    def suite(self, *flags, fail=False, path=None, targets=None):
        """The report of `test --json`, checked against its schema and its own totals."""
        targets = targets or self.targets
        report = json.loads(self.invoke("test", path or self.path, "--json", "--target", *targets, "-o", self.out, *flags, fail=fail))
        conforms(report, SCHEMA)
        rows, summary = report["results"], report["summary"]
        failed = sum(r["status"] == "failed" for r in rows)
        assert summary["success"] == (not fail) and summary["total"] == len(rows), summary
        assert summary["failed"] == failed and summary["errors"] == len(report["errors"]), summary
        assert sum(t["total"] for t in summary["targets"]) == len(rows), summary
        return report

    def statuses(self, report, target):
        return [r["status"] for r in report["results"] if r["target"] == target]


def cases(t):
    """Regressions A-M of the 0.2 brief, one document each."""
    for name, body, outcome, *more in v02_cases.CASES:
        files = more[0] if more else {}
        for file, text in files.items():
            (t.work / file).write_text(text, encoding="utf-8")
        t.write(body)
        kind, _, text = outcome.partition(": ")
        try:
            if kind == "error":
                t.invoke("check", t.path, fail=True, contains=text)
            else:
                t.invoke("check", t.path)
                linked = "f.py" in files
                for target in t.targets if "Test" in body else ():
                    if not linked or target in ("c", "python"):
                        t.invoke("test", t.path, "--target", target, "-o", t.out, fail=kind == "fails", contains=text or None)
        except AssertionError as e:
            raise AssertionError(f"case: {name}\n{e}") from None
        for file in files:
            (t.work / file).unlink()


def files(t):
    """J. The same CSV rules hold for tables of cases and for data, and a bad file never passes."""
    csv = t.work / "c.csv"
    for data, problem in v02_cases.FILES:
        csv.write_bytes(data)
        t.write(HALF + "## Tests: half\n\nFrom `c.csv`.\n")
        t.invoke("check", t.path, fail=bool(problem), contains=problem or None)
        if not problem:
            t.suite()
    csv.unlink()
    t.invoke("test", t.path, "--list", fail=True)                                      # D. a missing file
    t.write(HALF + "## Test: a\n\nCheck that half(2.0) = 1.0.\n\n## Main\n\n1. Print half(4.0).\n\n"
            "## Tests: half\n\nFrom `c.csv`.\n")
    t.invoke("run", t.path, "--target", t.targets[0], "-o", t.out, contains="2.0")     # a run needs no test data
    csv.write_bytes(b'\xef\xbb\xbfexpected,case,x,error\r\n1,"exact, ""one""",2,\r\n,"two\nlines",-1,negative\r\n'
                    b',wrong,-2,other\r\n,no error,0,other')
    t.write(HALF + "## Tests: half\n\nFrom `c.csv`.\n")
    report = t.suite(fail=True)
    for target in t.targets:
        rows = [r for r in report["results"] if r["target"] == target]
        assert [r["status"] for r in rows] == ["passed", "passed", "failed", "failed"]
        assert [r["line"] for r in rows] == [2, 3, 5, 6] and {Path(r["source"]).name for r in rows} == {"c.csv"}
        assert (rows[2]["expected"], rows[2]["actual"], rows[2]["inputs"]) == ("'other'", "'negative'", "x = -2.0"), rows[2]
    csv.write_text("velocity,time,expected\n-2,3,-7\n", encoding="utf-8")              # E
    t.write("## Function: displacement\n\n| input | type |\n|---|---|\n| velocity | number |\n| time | number |\n\nGives a number.\n\n"
            "Defined by *velocity* × *time*.\n\n### Tests\n\nFrom `c.csv`.\n")
    for row in t.suite(fail=True)["results"]:
        assert (row["actual"], row["expected"], row["difference"], row["inputs"]) == ("-6.0", "-7.0", "1", "velocity = -2.0, time = 3.0"), row


def runner(t):
    """B, C, F, G. Every case runs, and neither the output nor the tests can hide the other's failure."""
    program = '## Main\n\n1. Print "OK".\n\n'
    output = "## Output\n\n```text\nOK\n```\n"
    wrong = '## Tests\n\n### Impossible\n\n1. Check that 1 = 2; otherwise stop with "must fail".\n\n'
    for version in ("algodown: 0.1\n", ""):                                           # M. prose in 0.1
        t.write(program + wrong + output, HEADER.replace("algodown: 0.2\n", version))
        t.invoke("test", t.path, "--target", *t.targets, "-o", t.out)
        t.invoke("check", t.path, "--as-0.2", contains="`Impossible` is documentation in 0.1 and a test in 0.2")
    t.write("## Main\n\n1. Print 1.\n\n### More\n\n1. Print 2.\n\n### Words\n\nPlain.\n\n## Class: A\n\n| field | type |\n|---|---|\n| x | number |\n\n"
            "### twice\n\nGives a number.\n\n1. Return *self*.x × 2.0.\n", HEADER.replace("algodown: 0.2\n", ""))
    notes = t.invoke("check", t.path, "--as-0.2", contains="`More` has steps that run in 0.1 and are documentation in 0.2")
    assert "Words" not in notes and "twice" not in notes, notes
    t.write(program + wrong + ONE + output)
    report = t.suite(fail=True)
    for target in t.targets:
        assert t.statuses(report, target) == ["failed", "passed", "passed"]
    assert report["results"][0]["message"] == "must fail" and report["results"][0]["name"] == "Impossible"
    assert len(t.suite("--filter", "one")["results"]) == len(t.targets)
    report = t.suite("--filter", "missing", fail=True)
    assert not report["results"] and report["errors"]
    listed = t.suite("--list")["results"]
    assert {r["status"] for r in listed} == {"listed"} and len(listed) == 3 * len(t.targets)
    t.invoke("run", t.path, "--target", t.targets[0], "-o", t.out, contains="OK")
    t.write(program + ONE + output.replace("OK", "NO"))
    for row in t.suite(fail=True)["results"]:
        assert row["status"] == ("failed" if row["name"] == "Output" else "passed")
        assert row["name"] != "Output" or (row["expected"], row["actual"]) == ("`NO`", "`OK`"), row
    t.write("## Test: a\n\nCheck that *zz* = 1.\n")
    report = t.suite(fail=True)                                                       # said once, not once a target
    assert not report["results"] and len(report["errors"]) == 1 and report["errors"][0]["line"] == 8

    # Names that the generated programs could use themselves, more cases than one program holds, and arguments.
    rows = "".join(f"| {i} | {i if i != 150 else 0} |\n" for i in range(1, 251))
    t.write("## Functions\n\n```algodown\ndef first(x: int) -> int:\n    return x\n\ndef test_case_1(last: int) -> int:\n    return last\n```\n\n"
            "## Tests: first\n\n| x | expected |\n|---|---|\n" + rows + "\n## Test: names\n\nCheck that test_case_1(3) = 3.\n\n"
            "## Test: arguments\n\nCheck that the length of the program arguments = 0.\n")
    report = t.suite(fail=True)
    for target in t.targets:
        states = t.statuses(report, target)
        assert len(states) == 252 and states.count("failed") == 1 and states[149] == "failed"

    # A list beside a call that changes it: most targets need a statement of its own for the call.
    t.write('## Class: Box\n\n| field | type |\n|---|---|\n| xs | list of whole numbers |\n\n```algodown\ndef grow(self) -> int:\n    self.xs.append(1)\n    return 1\n```\n\n## Functions\n\n```algodown\ndef total(xs: list[int], more: int) -> int:\n    return sum(xs) + more\n```\n\n## Main\n\n```algodown\nb = Box([1])\nn = total(b.xs, b.grow()) if len(b.xs) > 0 else 0\nprint(n)\n```\n')
    for target in t.targets:
        fail = target != "python"
        t.invoke("run", t.path, "--target", target, "-o", t.work / "beside", fail=fail,
                 contains="next to a call that changes one" if fail else "3")

    t.suite(path=FIXTURES / "names.md")
    behavior = t.suite(path=FIXTURES / "behavior.md", fail=True)
    judge(behavior, t.targets)


def judge(report, targets):
    """In behavior.md, exactly the cases that say so must fail."""
    for target in targets:
        rows = [r for r in report["results"] if r["target"] == target]
        assert len(rows) == 46 and sum("must fail" in r["name"] for r in rows) == 19, (target, rows)
        assert all(r["status"] in ("failed", "passed") for r in rows), rows
        wrong = [r for r in rows if (r["status"] == "failed") != ("must fail" in r["name"])]
        assert not wrong, wrong
        apart = {r["name"].split(" / ")[-1]: r["difference"] for r in rows}
        assert apart["must fail by one"] == apart["must fail large numbers in steps"] == "1", apart
        assert apart["must fail at the end of the range"] == "18446744073709551615" and apart["must fail tolerance"] == "0.1", apart
        assert all(r["category"] in ("assertion", "error", "incomplete") for r in rows if r["status"] == "failed")


def companions(t):
    link = HEADER.replace("---\n\n", "tests_for: probe.md\n---\n\n")
    t.write(HALF)
    t.write("## Test: far\n\nCheck that half(2.0) = 5.0.\n\n## Tests\n\n### Data: d\n\n| x |\n|---|\n| 3 |\n\n### near\n\n"
            "1. Check that half(4.0) = 2.0.\n2. Check that the length of *d* = 1.\n", link, "probe.test.md")
    for path in (t.path, t.work / "probe.test.md"):
        rows = t.suite(path=path, fail=True)["results"]
        assert [r["name"] for r in rows[:2]] == ["far", "near"] and {Path(r["source"]).name for r in rows} == {"probe.test.md"}
        assert (rows[0]["line"], rows[0]["status"], rows[1]["status"]) == (7, "failed", "passed")
    t.invoke("run", t.work / "probe.test.md", "--target", t.targets[0], fail=True, contains="only has tests")
    for body, header, text in [
        ("## Test: a\n\nCheck that *zz* = 1.\n", link, "probe.test.md:9:1"),
        ("## Function: f\n\nGives a number.\n\nDefined by 1.0.\n\n" + ONE, link, "only tests"),
        (ONE, link.replace("probe.md", "other.md"), "probe.md"),
        (ONE, link.replace("0.2", "0.1"), "0.2"),
        ("Words.\n", link, "no tests"),
    ]:
        t.write(body, header, "probe.test.md")
        t.invoke("check", t.path, fail=True, contains=text)
    t.write(HALF + "## Test: one\n\nCheck that 1 = 1.\n")
    t.write(ONE, link, "probe.test.md")
    t.invoke("check", t.path, fail=True, contains="one")                               # the same name in both files
    companion = t.work / "probe.test.md"
    companion.write_bytes(b"\xff")
    report = t.suite(fail=True)
    assert not report["results"] and len(report["errors"]) == 1, report
    error = report["errors"][0]
    assert Path(error["source"]) == companion and "not UTF-8" in error["message"], error
    companion.unlink()


def tools(t):
    """fmt, the migration check and a dataset that is too large."""
    t.write("##  Function: f\n\n| input | type |\n|---|---|\n| x | number |\n\nGives a number.\n\n1. Let *t* be 0.0.\n"
            "1. For each *i* in [1.0, 2.0]:\n    1. Increase *t* by *i*.\n    1. Increase *t* by 1.0.\n5. Return *t* × *x*.\n\n"
            "### Notes\n\n1. a\n1. b\n\n### Test: a\n\n1. Check that f(1.0) = 5.0.\n1. Check that f(0.0) = 0.0.\n")
    t.invoke("fmt", "--check", t.path, fail=True)
    before = t.path.read_text(encoding="utf-8")
    text = t.invoke("fmt", t.path)
    assert "\n2. For each" in text and "\n   2. Increase" in text and "\n3. Return" in text and "\n2. Check" in text
    assert "\n1. a\n1. b\n" in text and t.path.read_text(encoding="utf-8") == before
    t.path.write_bytes(text.encode("utf-8"))
    t.invoke("fmt", "--check", t.path)
    t.suite()
    (t.work / "c.csv").write_text("a\n" + "x" * 100 + ("\n" + "y" * 99) * 4000 + "\n", encoding="utf-8")
    t.write("## Data: d\n\nFrom `c.csv`.\n\n" + ONE)
    t.invoke("check", t.path, fail=True, contains="too large")


def examples(t):
    for spec in sorted([*EXAMPLES.glob("*.md"), *EXAMPLES.glob("host/*.md")]):
        if spec.name.endswith(".test.md"):
            continue
        t.invoke("check", spec)
        t.invoke("fmt", "--check", spec)
        targets = [x for x in t.targets if spec.name != "calibration.md" or x in ("c", "python")]
        rows = t.suite(path=spec, targets=targets)["results"] if targets else []
        assert rows or not targets, spec
    if "javascript" in t.targets:
        t.invoke("build", EXAMPLES / "calibration.md", "--target", "javascript", "-o", t.out, fail=True, contains="no javascript implementation")
    folder = t.work / "lab"
    shutil.copytree(EXAMPLES, folder)
    lab = folder / "mechanics.md"
    text = lab.read_text(encoding="utf-8")
    lab.write_text(text.replace("| g |", "| s |"), encoding="utf-8")
    t.invoke("check", lab, fail=True, contains="dimensions")
    lab.write_text(text, encoding="utf-8")
    (folder / "grams.csv").write_text("force,mass,observed\n10,2000,99\n2,1,2000\n", encoding="utf-8")
    t.invoke("run", lab, "--target", t.targets[0], "-o", t.out / "normal", contains="5.0")
    t.suite("--filter", "Experimental agreement", path=lab, fail=True)


def guide(t):
    """Every complete document in the guide runs as it is shown."""
    blocks = re.findall(r"^````markdown\n(---\n.*?)^````$", GUIDE.read_text(encoding="utf-8"), re.M | re.S)
    assert len(blocks) >= 5, len(blocks)
    for file in ("motion.csv", "readings.csv"):
        shutil.copy(EXAMPLES / file, t.work / file)
    for block in blocks:
        t.path.write_bytes(block.encode("utf-8"))
        t.invoke("check", t.path)
        t.suite()


def libraries(t):
    """H. A library has the functions and none of the tests, and does not need their files."""
    t.write(HALF + "## Tests: half\n\nFrom `gone.csv`.\n\n## Test: b\n\nCheck that half(2.0) = 1.0.\n")
    lib = t.out / "library"
    t.invoke("build", t.path, "--library", "--target", "python", "-o", lib)
    text = (lib / "probe.py").read_text(encoding="utf-8")
    assert "def half" in text and "@algodown" not in text and "test" not in text.lower().replace("tests", "test")
    t.invoke("build", EXAMPLES / "statistics.md", "--library", "--target", "python", "-o", lib)
    subprocess.run([sys.executable, "-B", "-c", "import probe, observations as o; assert probe.half(3.0) == 1.5; "
                    "assert o.positive_mean() == 3.0; assert o.load_readings()[0].station == '001'"], cwd=lib, check=True)
    results = t.work / "results.csv"
    subprocess.run([sys.executable, "-B", EXAMPLES / "host/analyze.py", COMPILER, results], check=True)
    assert results.read_text(encoding="utf-8").splitlines()[1] == "dry,57.1,56.18,yes"


def compatibility(t):
    """M. An ordinary 0.1 document gives the same program when it opts in to 0.2."""
    compared = 0
    for spec in sorted([*(ROOT / "algodown/conformance").glob("*.md"), *(ROOT / "docs/examples").glob("*.md"),
                        *(ROOT / "docs/examples/algorithms").glob("*.md")]):
        text = spec.read_text(encoding="utf-8")
        if not re.match(r"---\n(?:.*\n)*?project:", text) or re.search(r"^## Data: ", text, re.M):
            continue
        old = re.sub(r"^algodown: .*\n", "", text, count=1, flags=re.M)
        built = {}
        for version, opened in (("0.1", "---\n# 0.1\n"), ("0.2", "---\nalgodown: 0.2\n")):
            folder = t.work / version
            shutil.rmtree(folder, ignore_errors=True)
            folder.mkdir()
            for extra in spec.parent.iterdir():
                if extra.is_file() and extra.suffix != ".md":
                    shutil.copy(extra, folder)
            (folder / spec.name).write_text(old.replace("---\n", opened, 1), encoding="utf-8")
            target = "c" if "parallel" in text else "python"
            t.invoke("build", folder / spec.name, "--target", target, "-o", folder / "out")
            built[version] = {p.name: p.read_bytes() for p in (folder / "out").rglob("*") if p.is_file()}
        assert built["0.1"] == built["0.2"], spec
        compared += 1
    assert compared >= 50, compared
    return compared


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("targets", nargs="*", default=["c", "python", "javascript"])
    targets = parser.parse_args().targets
    for group in (cases, files, runner, companions, tools, examples, guide, libraries, compatibility):
        if group in (libraries, compatibility) and "python" not in targets:
            continue
        with tempfile.TemporaryDirectory(prefix="algodown café ") as folder:
            group(Checks(Path(folder).resolve(), targets))
        print(f"0.2 {group.__name__} passed", flush=True)
    print("0.2 checks passed on", ", ".join(targets))


if __name__ == "__main__":
    main()
