"""Run the 0.2 fixtures with each requested pack, and print the table of docs/targets.md.

python3 -B algodown/tests/v02_targets.py [TARGET ...]     (default: the 26 ordinary targets)

Each cell counts the expected outcomes, including the deliberate failures in Behavior.
"""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from v02 import COMPILER, EXAMPLES, FIXTURES, HEADER, ROOT, SCHEMA, conforms, judge

SPECS = [EXAMPLES / f"{name}.md" for name in ("arithmetic", "mechanics", "search", "sorting", "statistics", "weather", "collision")]


def external_source():
    source = (ROOT / "algodown/conformance/native_code.md").read_text(encoding="utf-8")
    blocks = source[source.index("```python"):source.index("## Main")]
    return HEADER + """## External: checksum

| input | type |
|---|---|
| text | text |

Gives a whole number.

""" + blocks + """## Tests: checksum

| text | expected |
|---|---|
| hello | 162025 |
"""


def main():
    everything = (ROOT / "algodown/built-targets.txt").read_text().split()[:26]
    targets = sys.argv[1:] or everything
    documented = (ROOT / "docs/targets.md").read_text(encoding="utf-8")
    failed = []
    with tempfile.TemporaryDirectory(prefix="v02-") as work:
        native = Path(work) / "external.md"
        native.write_text(external_source(), encoding="utf-8")
        specs = [*SPECS, native, FIXTURES / "names.md", FIXTURES / "behavior.md"]
        table = ["| Pack | " + " | ".join(s.stem.capitalize() for s in specs) + " |", "|---|" + "---:|" * len(specs)]
        for target in targets:
            cells = []
            for spec in specs:
                run = subprocess.run([COMPILER, "test", spec, "--target", target, "--json", "-o", Path(work) / spec.stem],
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                count = 0
                try:
                    report = json.loads(run.stdout)
                    conforms(report, SCHEMA)
                    rows = report["results"]
                    summary = report["summary"]
                    assert not report["errors"] and summary["errors"] == 0
                    assert all(r["target"] == target for r in rows)
                    assert len(rows) == summary["total"] > 0
                    assert summary["passed"] == sum(r["status"] == "passed" for r in rows)
                    assert summary["failed"] == sum(r["status"] == "failed" for r in rows)
                    assert summary["success"] == (run.returncode == 0)
                    if spec.stem == "behavior":
                        judge(report, [target])
                        assert run.returncode == 1
                        count = len(rows)
                    else:
                        count = report["summary"]["passed"]
                        assert run.returncode == 0 and count == report["summary"]["total"] > 0
                except (AssertionError, KeyError, ValueError):
                    failed.append((target, spec.stem))
                    print(target, spec.stem, run.stdout.decode("utf-8", "replace"), run.stderr.decode("utf-8", "replace"), flush=True)
                    cells.append("failed")
                    continue
                cells.append(str(count))
            table.append(f"| {target} | " + " | ".join(cells) + " |")
            if table[-1] not in documented.splitlines():
                failed.append((target, "docs/targets.md"))
            print(table[-1], flush=True)
    print("\n" + "\n".join(table))
    if failed:
        sys.exit(f"Failed target fixtures: {failed}")
    if targets == everything and "\n".join(table) not in documented:
        sys.exit("the 0.2 table in docs/targets.md differs from this run")


if __name__ == "__main__":
    main()
