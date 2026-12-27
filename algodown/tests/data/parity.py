"""Exercise the installed compiler and each generated engine against fixed answers."""
import csv
import datetime
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[2]
compiler = Path(os.environ.get("ALGODOWN_COMPILER", root / "algodown/build/algodown")).resolve()
engines = sys.argv[1:] or ["pandas", "sqlite"]
meters = here / "meters/spec.md"
hvac = here / "hvac/spec.md"


def invoke(*args, fail=False, **env):
    result = subprocess.run([compiler, *args], capture_output=True, encoding="utf-8",
                            env=dict(os.environ, PYTHON=sys.executable, **env))
    if (result.returncode != 0) != fail:
        raise AssertionError(f"{args}: {result.returncode}\n{result.stdout}\n{result.stderr}")
    return result


def compare(label, actual, columns, rows, rejected=0, filtered=0):
    for key, expected in (("columns", columns), ("rejected", rejected), ("filtered", filtered)):
        assert actual[key] == expected, (label, key, actual[key], expected)
    assert len(rows) == len(actual["rows"]), (label, "row count", len(actual["rows"]), len(rows))
    for i, (got, want) in enumerate(zip(actual["rows"], rows), 1):
        assert len(want) == len(got) == len(columns), (label, i, "width")
        for (name, kind), a, b in zip(columns, got, want):
            if b is not None and kind == "number":
                b = float(b)
            same = type(a) is type(b) and a == b
            if same and isinstance(b, float):
                same = struct.pack(">d", a) == struct.pack(">d", b)
            line = actual.get("lines", {}).get(name, "?")
            assert same, f"{label}, line {line}, row {i}, column {name}: expected {b!r}, got {a!r}"


def schema(names, types):
    kinds = dict(s="text", i="int", n="number", t="time", b="bool")
    return [[col, kinds[k]] for col, k in zip(names.split(), types, strict=True)]


readings = schema("meter people kwh per_person", "sinn")
answers = [["B", 2, 9.0, 4.5], ["A", 0, 6.0, None], ["B", 2, 9.0, 4.5]]


def test_comparator():
    for bad in (answers[::-1][1:] + answers[:1], answers[:-1],
                [answers[0], answers[1][:3] + [0.0], answers[2]],
                [answers[0][:3] + [math.nextafter(4.5, 5)], *answers[1:]]):
        try:
            compare("mutation", dict(columns=readings, rows=bad, rejected=0, filtered=0), readings, answers)
        except AssertionError:
            continue
        raise AssertionError("comparator accepted corrupt rows")


def check_error(spec, text, part, line):
    spec.write_text(text, encoding="utf-8")
    result = invoke("check", "--json", spec, fail=True)
    diagnostic = json.loads(result.stdout)["diagnostics"][0]
    assert diagnostic["line"] == line and part in diagnostic["message"], diagnostic


def run(engine, spec, work, *args, fail=False):
    return invoke("run", spec, "-o", work / "résultats here", "--", "--engine", engine,
                  "--json", *args, fail=fail)


def check_cases(work, engine):
    def result(spec, *args):
        return json.loads(run(engine, spec, work, *args).stdout)

    measured = result(meters)
    compare(engine, measured, readings, answers, 1, 2)
    assert measured["lines"]["per_person"] == meters.read_text(encoding="utf-8").split("2. Add")[0].count("\n") + 1
    invoke("test", meters, "-o", work, ALGODOWN_ENGINE=engine)
    pairs = schema("a b nearest hundreds cents ratio remainder bounded score between either both selected missing equal",
                   "nnnnnnnnnbbbnbb")
    T, F, N = True, False, None
    expressions = here / "expressions.md"
    expected = [
        [7, 2, 7, 7000, 2, 3.5, 1, 1, 11, F, T, T, 7, F, F],
        [-7.5, 2, -8, -7400, 2, -3.75, .5, -1, 11.5, F, T, F, 2, F, F],
        [0, 0, 0, 0, 0, N, N, 0, 0, F, F, F, 0, F, T],
        [N, 2, N, N, 2, N, N, N, N, N, T, N, 2, T, N],
        [2.5, -4, 2, 2600, -4, -.625, -1.5, 1, 18.5, T, T, F, 2.5, F, F],
        [-3, 0, -3, -3000, 0, N, N, -1, 3, F, F, F, 0, F, F],
        [N] * 13 + [T, N],
        [.125, 2.675, 0, 200, 2.68, .04672897196261683, .125, .125, 7.280624999999999, T, T, F, 2.675, F, F],
        [-.125, 1.005, -0.0, -100, 1, -.12437810945273634, .8799999999999999, -.125,
         1.1350249999999997, F, T, F, 1.005, F, F],
        [1e17, 3, 1e17, 1e20, 3, 3.3333333333333332e16, 1, 1, 1.0000000000000002e17, F, T, T, 1e17, F, F],
    ]
    if engine == "postgres":
        failure = run(engine, expressions, work, fail=True)
        assert "floating remainder" in failure.stderr and "line 18" in failure.stderr, failure.stderr
        spec = work / "expressions.md"
        spec.write_text(expressions.read_text(encoding="utf-8").replace("a % b", "a / b"))
        (work / "pairs.csv").write_bytes((here / "pairs.csv").read_bytes())
        expressions = spec
        for row in expected:
            row[6] = row[5]
    compare(engine, result(expressions), pairs, expected)
    spec = work / "測定.md"
    source = work / "readings.csv"
    header = meters.read_text(encoding="utf-8").split("1. Keep rows")[0]
    source.write_text("meter,people,kwh\n,-1,0\nNA,,\né,1,1e16\né,2,1\né,3,-1e16\nZ,4,0\n", encoding="utf-8")
    spec.write_text(header + """- fill `people` with `0`
- drop rows where `kwh == 0`
- add `flag` = `meter > 'Z'`
- drop columns `people`
""", encoding="utf-8")
    compare(engine, result(spec), schema("meter kwh flag", "snb"),
            [["NA", N, F], ["é", 1e16, T], ["é", 1, T], ["é", -1e16, T]], 1, 1)
    spec.write_text(header + "- add `next` = `people + 1`\n", encoding="utf-8")
    for value, error in (("9223372036854775807,1", "overflow"), ("1,nan", "kwh"), ("2.1,3", "people")):
        source.write_text(f"meter,people,kwh\nB,{value}\n", encoding="utf-8")
        msg = run(engine, spec, work, fail=True).stderr
        assert error in msg and "row 2" in msg, msg
    # Numbers are read as school mathematics writes them (docs/semantics.md,
    # "Numbers from text"): spaces, tabs and line breaks around the number, a
    # sign, and for a number a decimal point and an exponent. Too small a
    # number reads as zero with its sign.
    source.write_bytes('meter,people,kwh\nB, 7 ,\t2.5e1 \nC,+3,1e-400\nD,"-0\n",-1E-400\nE,007,-0.5\n'.encode())
    compare(engine, result(spec), schema("meter people kwh next", "sini"),
            [["B", 7, 25.0, 8], ["C", 3, 0.0, 4], ["D", 0, -0.0, 1], ["E", 7, -0.5, 8]])
    # Everything else stops the pipeline at its row and column.
    for value, column, error in (
            ("1,inf", "kwh", "'inf' is not a number"), ("1,-Infinity", "kwh", "is not a number"),
            ("1,NaN", "kwh", "is not a number"), ("1,.5", "kwh", "is not a number"),
            ("1,5.", "kwh", "is not a number"), ('1,"1,000"', "kwh", "'1,000' is not a number"),
            ("1,1 000", "kwh", "is not a number"), ("1,1_000", "kwh", "is not a number"),
            ("1,0x10", "kwh", "is not a number"), ("1,1d5", "kwh", "is not a number"),
            ("1,\u0661", "kwh", "is not a number"), ("1,\u00a05", "kwh", "is not a number"),
            ("1,\f5", "kwh", "is not a number"), ("1, ", "kwh", "is not a number"),
            ("1,1e400", "kwh", "'1e400' is outside the range of a number"),
            ("4.0,1", "people", "'4.0' is not a whole number"), ("1e2,1", "people", "is not a whole number"),
            ("--1,1", "people", "is not a whole number"), ("\uff11,1", "people", "is not a whole number"),
            ("9223372036854775808,1", "people", "outside the range of a whole number"),
            ("-9223372036854775809,1", "people", "outside the range of a whole number"),
            ("1" * 30 + ",1", "people", "outside the range of a whole number")):
        source.write_bytes(f"meter,people,kwh\nB,{value}\n".encode())
        msg = run(engine, spec, work, fail=True).stderr
        assert error in msg and "row 2" in msg and f"column {column}" in msg, (value, msg)

    # Each result column is the answer to one written step. The first
    # difference is reported with that step's line and output coordinates.
    source.write_text("meter,people,kwh\nNA,7,2\nA,,2\nB,0,\nC,,\nD,3,-4\n", encoding="utf-8")
    spec.write_text(header + """1. Add `none` = `people / 0`.
2. Add `different` = `people != 7`.
3. Add `either` = `people > 1 or is_null(people)`.
4. Add `both` = `people > 1 and kwh > 1`.
5. Add `choose` = `if_else(not (people != kwh), 1, 0)`.
6. Add `rest` = `people % -2`.
""", encoding="utf-8")
    compare(engine, result(spec), schema("meter people kwh none different either both choose rest", "sinnbbbii"), [
        ["NA", 7, 2, N, F, T, T, 0, -1], ["A", N, 2, N, N, T, N, 0, N],
        ["B", 0, N, N, T, F, F, 0, 0], ["C", N, N, N, N, T, N, 0, N],
        ["D", 3, -4, N, T, T, F, 0, -1],
    ])
    # Execute just the original Data section. Exercise all 12,960 input records.
    body = hvac.read_text(encoding="utf-8").split("## Model:")[0]
    spec.write_text(body.replace("- source on spark: `main.energy.readings`", ""), encoding="utf-8")
    (work / "data").mkdir(exist_ok=True)
    source = work / "data/readings.csv"
    # Recreate the seeded input away from the user's examples. The checked-out
    # project only contains make_data.py, and a local CSV may have been edited.
    if not source.exists():
        make = work / "make_data.py"
        make.write_bytes((hvac.parent / "make_data.py").read_bytes())
        subprocess.run([os.environ.get("ALGODOWN_DATA_PYTHON", sys.executable), make],
                       check=True, stdout=subprocess.DEVNULL)
    rows = []
    with source.open(encoding="utf-8", newline="") as f:
        for record in csv.DictReader(f):
            kwh = float(record["kwh"])
            if kwh >= 400:
                continue
            t = datetime.datetime.fromisoformat(record["ts"])
            temp = float(record["outdoor_temp_c"])
            count = int(float(record["occupancy"] or 0))
            hot, cold = max(0., temp - 18.), max(0., 16. - temp)
            rows.append([record["building_id"], record["ts"], temp, count, kwh, t.hour,
                         t.isoweekday() > 5, hot, cold, count / (hot + cold) if hot + cold else N])
    assert len(rows) == 12955 and any(row[-1] is N for row in rows)
    columns = schema("building_id ts outdoor_temp_c occupancy kwh hour is_weekend cooling_deg heating_deg occ_per_deg",
                     "stninibnnn")
    compare(engine, result(spec), columns, rows, 0, 5)
    print(f"{engine}: meter, arithmetic, missing values, errors and {len(rows)} HVAC rows passed.")


def check_switching(work):
    # Compile once without reading either CSV. Select the table and engine
    # later, even when the script is run from a different directory.
    spec = work / "tables.md"
    spec.write_text("""---
project: tables
---

## Data: weekdays

- source: `days.csv`

| column | type | rule |
|---|---|---|
| day | time | required |
| open_now | bool | |
| name | text | one of North, South |
| stock | int | 0..10 |

1. Add `index` = `weekday(day)`.
2. Fill `open_now` with `False`.
3. Drop rows where `not open_now`.

## Data: empty

- source: `empty.csv`

| column | type |
|---|---|
| amount | int |

1. Add `total` = `amount + 1`.
""", encoding="utf-8")
    invoke("check", spec)
    invoke("build", spec, "-o", work / "out")
    (work / "days.csv").write_text(
        "stock,open_now,name,day\n"
        "0,true,North,2026-01-05 13:15:00\n"
        "10,1,South,2026-01-11 08:00:00\n"
        "3,,South,2026-01-10 18:30:00\n"
        "15,true,invalid,\n"
    , encoding="utf-8")
    (work / "empty.csv").write_text("amount\n", encoding="utf-8")
    for engine in engines:
        def read(dataset):
            program = work / "out/tables.py"
            raw = subprocess.check_output(
                [sys.executable, program, "--spec-path", spec, "--dataset", dataset,
                 "--engine", engine, "--json"],
                env=dict(os.environ, ALGODOWN_ENGINE="invalid"),
                encoding="utf-8", stderr=subprocess.PIPE)
            return json.loads(raw)
        compare(engine, read("weekdays"), schema("day open_now name stock index", "tbsii"),
                [["2026-01-05 13:15:00", True, "North", 0, 0],
                 ["2026-01-11 08:00:00", True, "South", 10, 6]], 1, 1)
        compare(engine, read("empty"), schema("amount total", "ii"), [])
        print(f"{engine}: dataset selection and empty input passed.")


def main():
    test_comparator()
    with tempfile.TemporaryDirectory(prefix="algodown données ") as name:
        work = Path(name)
        spec = work / "bad.md"
        text = meters.read_text(encoding="utf-8")
        line = lambda word: text[:text.index(word)].count("\n") + 1
        check_error(spec, text.replace("kwh / people", "missing / people"), "missing", line("2. Add"))
        check_error(spec, text.replace("kwh < 400", "kwh + 400"), "bool", line("1. Keep"))
        check_error(spec, text.replace("kwh / people", "round(kwh, 16)"), "round", line("2. Add"))
        check_error(spec, text.replace("| number |", "| decimal |"), "decimal", line("| kwh |"))
        check_error(spec, text.replace("| >= 0 |", "| >= .5 |"), "bound `.5` is not a number", line("| people |"))
        check_error(spec, text.replace("kwh / people", "kwh.real"), "unsupported", line("2. Add"))
        check_error(spec, text.replace("per_person", "people"), "already exists", line("2. Add"))
        check_error(spec, text.replace("readings.csv", "https://example.invalid/a.csv"), "local", line("- source"))
        check_switching(work)
        for engine in engines:
            check_cases(work, engine)


if __name__ == "__main__":
    main()
