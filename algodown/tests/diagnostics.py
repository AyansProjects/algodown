"""Replay docs/diagnostics.md. Add --schema for Draft 2020-12 validation."""

import argparse
import copy
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
COMPILER = Path(os.environ.get("ALGODOWN_COMPILER", ROOT / "algodown/build/algodown")).resolve()
SCHEMAS = ROOT / "algodown/schema"
GALLERY = (ROOT / "docs/diagnostics.md").read_text(encoding="utf-8")
CASES = {
    "spelling.md": "MDC2001",
    "period.md": "MDC1200",
    "operands.md": "MDC2002",
    "limit.md": "MDC2003",
    "sharing.md": "MDC2004",
    "display.md": "MDC2005",
    "iteration.md": "MDC2006",
    "syntax.md": "MDC1300",
    "fence.md": "MDC1104",
    "profile.md": "MDC1103",
}


def require(condition, detail):
    if not condition:
        raise AssertionError(detail)


def schema(version):
    path = SCHEMAS / f"diagnostics-v{version}.schema.json"
    return json.loads(path.read_text(encoding="utf-8"))


def contract():
    old, new = schema(1), schema(2)
    item = new["properties"]["diagnostics"]["items"]
    codes = item["properties"]["code"]["enum"]
    require(len(set(codes)) == len(codes), "duplicate code")
    require(re.findall(r"^\| `MDC(\d{4})` \|", GALLERY, re.M) ==
            [code[3:] for code in codes], "code index differs from schema")
    header = (ROOT / "algodown/core/errors.h").read_text(encoding="utf-8")
    numbers = re.findall(r"^\s+MD_DIAG_\w+ = (\d{4}),", header, re.M)
    require(["MDC" + n for n in numbers] == codes, "compiler and schema disagree")
    require(new["properties"]["version"] == {"const": 2}, "incorrect v2 marker")
    require("code" in item["required"], "optional code")
    del item["properties"]["code"]
    item["required"].remove("code")
    new["properties"]["version"] = {"const": 1}
    for key in ("$id", "title"):
        del new[key], old[key]
    require(new == old, "v2 must preserve the entire v1 contract")
    return set(codes)


def invoke(work, args, expected):
    result = subprocess.run([str(COMPILER), "check", *args], cwd=work, capture_output=True)
    require(result.returncode == expected, (args, expected, result))
    if expected == 2:
        require(not result.stdout and b"Usage:" in result.stderr, result)
    else:
        require(not result.stderr, result)
    return result.stdout.decode("utf-8").replace("\r\n", "\n")


def check(work, name, codes, validators, expected_json=None):
    status = 1 if codes else 0
    data = {}
    for version, flag in [(1, "--json"), (2, "--json=v2")]:
        raw = invoke(work, [flag, name], status)
        require(invoke(work, [name, flag], status) == raw, (name, flag, "argument order"))
        if version == 2:
            if expected_json is not None:
                require(raw == expected_json, (name, raw, expected_json))
            print(f"check {flag} {name} exit {status}\n{raw}", end="")
        data[version] = json.loads(raw)
        require(data[version]["version"] == version, raw)
        if validators:
            validators[version].validate(data[version])
    copy_v2 = copy.deepcopy(data[2])
    copy_v2["version"] = 1
    actual = [d.pop("code") for d in copy_v2["diagnostics"]]
    require(actual == codes, (name, actual, codes))
    require(copy_v2 == data[1], (name, "v1 fields changed", data))
    for d in data[2]["diagnostics"]:
        require(d["file"] == name and d["col_end"] > d["col_start"] >= 1, d)
        require(d["line"] >= 1 and d["severity"] == "error", d)
    return data[2]


def gallery(work, validators):
    # Each embedded specification contains its own unnumbered ## Main.
    blocks = re.split(r"^## (?=\d+\. |Code index$|Reproduce the checks$)", GALLERY, flags=re.M)
    cases = [b for b in blocks if re.match(r"\d+\. ", b)]
    require(len(cases) == GALLERY.count("**Invalid specification**") ==
            GALLERY.count("```json\n") == 10, "expected exactly ten examples")
    for number, (part, (name, code)) in enumerate(zip(cases, CASES.items()), 1):
        require(part.startswith(f"{number}. "), part)
        require(f"algodown check --json=v2 {name}\n" in part, name)
        invalid, fixed = re.findall(r"^````markdown\n(.*?)^````$", part, re.M | re.S)
        expected, = re.findall(r"^```json\n(.*?)^```$", part, re.M | re.S)
        path = work / name
        path.write_bytes(invalid.encode())
        result = check(work, name, [code], validators, expected)
        diagnostic, = result["diagnostics"]
        line, column = diagnostic["line"], diagnostic["col_start"]
        require(f"**`{code}` · line {line}, column {column}** · `{name}`" in part, name)
        require(f"| `{code}` | {line} | {column} |" in blocks[0], name)
        if number == 1:
            sample = result
            edit, = diagnostic["edits"]
            lines = invalid.splitlines(keepends=True)
            index = edit["line"] - 1
            text = lines[index]
            lines[index] = text[:edit["col_start"] - 1] + edit["replacement"] + text[edit["col_end"] - 1:]
            require("".join(lines) == fixed, "suggested edit disagrees with correction")
        path.write_bytes(fixed.encode())
        check(work, name, [], validators, '{"version":2,"diagnostics":[]}' + "\n")
    print("10 published errors and all 10 corrected specifications matched exactly.")
    return sample


def other_cases(work, validators):
    # Exercise other categories, Unicode ranges, multi-error ordering and usage.
    main = "---\nproject: test\n{meta}---\n\n## Main\n\n"
    step = "1. Print 42.\n"
    fence = "```algodown\n{}\n```\n"
    tests = [
        ("missing", None, ["MDC1001"]),
        ("bytes", b"\xff\n", ["MDC1002"]),
        ("duplicate", main.format(meta="algodown: 0.1\nalgodown: 0.1\n") + step, ["MDC1100"]),
        ("old key", main.format(meta="mdcode: 0.1\n") + step, ["MDC1102"]),
        ("old fence", main.format(meta="") + "```mdcode\nprint(2)\n```\n", ["MDC1104"]),
        ("project", main.format(meta="").replace("test", "Invalid") + step, ["MDC1101"]),
        ("multiple", main.format(meta="algodown: 99.0\nprofile: quick\n") + step, ["MDC1102", "MDC1103"]),
        ("type", main.format(meta="") + fence.format("print(len(1))"), ["MDC2000"]),
        ("main", main.format(meta="") + step + "\n## Main\n\n" + step, ["MDC2007"]),
        ("target", main.format(meta="profile: fast\nlanguage: python\n") + step, ["MDC3000"]),
        ("data", main.format(meta="") + step + "\n## Data: sales\n\n- invalid\n", ["MDC3100"]),
        ("platform", main.format(meta="runs on: mars\n") + step, ["MDC3200"]),
        ("function", main.format(meta="") + step + "\n## Functions\n\n" + fence.format("def wrong(:"), ["MDC1300"]),
        ("café steps", main.format(meta="") + fence.format('count = 1\nprint("é😀", coutn)'), ["MDC2001"]),
        ("renamed", main.format(meta="") + "1. Print *missing*.\n", ["MDC2001"]),
    ]
    seen = set()
    for title, body, codes in tests:
        name = title + ".md"
        if body is not None:
            (work / name).write_bytes(body if isinstance(body, bytes) else body.encode())
        items = check(work, name, codes, validators)["diagnostics"]
        seen.update(codes)
        if title == "multiple":
            require([d["line"] for d in items] == [3, 4], items)
        if title == "café steps":
            require(items[0]["edits"] == [{"line": 9, "col_start": 13, "col_end": 18, "replacement": "count"}], items)
    for args in [["--json=v2"], ["--json=v3", name], ["--json", "--json=v2", name],
                 ["--json=v2", "--json", name], ["--json=v2", name, "--json=v2"]]:
        invoke(work, args, 2)
        print("check", *args, "exit 2")
    return seen


def reject_mutations(validator, sample):
    invalid = []
    for field in sample["diagnostics"][0]:
        doc = copy.deepcopy(sample)
        del doc["diagnostics"][0][field]
        invalid.append(("missing " + field, doc))
    for key, value in [("code", "MDC9999"), ("code", None), ("extra", True),
                       ("col_start", 0), ("line", 0), ("severity", "warning"),
                       ("hint", 3), ("edits", [{}])]:
        doc = copy.deepcopy(sample)
        doc["diagnostics"][0][key] = value
        invalid.append((f"{key}={value}", doc))
    invalid.append(("wrong version", dict(sample, version=1)))
    invalid.append(("unknown root field", dict(sample, extra=True)))
    for label, doc in invalid:
        require(not validator.is_valid(doc), "unexpected schema acceptance " + label)
    print(f"Schema rejected all {len(invalid)} invalid mutations.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--schema", action="store_true", help="require jsonschema and validate both versions")
    args = parser.parse_args()
    validators = {}
    if args.schema:
        from jsonschema import Draft202012Validator
        for version in (1, 2):
            spec = schema(version)
            Draft202012Validator.check_schema(spec)
            validators[version] = Draft202012Validator(spec)
    registered = contract()
    with tempfile.TemporaryDirectory(prefix="algodown diagnostics ") as tmp:
        work = Path(tmp)
        sample = gallery(work, validators)
        seen = other_cases(work, validators) | set(CASES.values())
    require(seen == registered, ("uncovered or unregistered codes", seen ^ registered))
    print(f"All {len(seen)} stable categories exercised. v1 fields preserved.")
    if validators:
        reject_mutations(validators[2], sample)
        print("Draft 2020-12 schema checks passed for v1 and v2.")


if __name__ == "__main__":
    main()
