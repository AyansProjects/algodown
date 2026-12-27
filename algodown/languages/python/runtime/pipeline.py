# SPDX-License-Identifier: MIT. Copyright (c) 2026 The Algodown authors. This Algodown runtime file is copied into the programs Algodown builds; keep this notice with it (MIT License: https://opensource.org/license/mit).
"""Run the checked steps listed at the end of this file."""
import argparse
import csv
from datetime import datetime
import json
import math
import operator
import os
from pathlib import Path
import re
import sys


def checked(value):
    if type(value) is int and not -(2**63) <= value < 2**63:
        raise ValueError("signed 64-bit overflow")
    if type(value) is float and not math.isfinite(value):
        raise ValueError("nonfinite number")
    return value


WHOLE_TEXT = re.compile(r"[ \t\r\n]*[+-]?[0-9]+[ \t\r\n]*")
NUMBER_TEXT = re.compile(r"[ \t\r\n]*[+-]?[0-9]+(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?[ \t\r\n]*")


def convert(text, kind):
    if not text:
        return None
    if "\0" in text:
        raise ValueError("unexpected NUL")
    if kind == "text":
        return text
    if kind == "time":
        if not re.fullmatch(r"\d{4}-\d\d-\d\d[ T]\d\d:\d\d:\d\d", text):
            raise ValueError("expected YYYY-MM-DD HH:MM:SS")
        return datetime.fromisoformat(text).isoformat(" ")
    if kind == "bool":
        if text.lower() not in ("true", "false", "0", "1"):
            raise ValueError("expected true or false")
        return text.lower() in ("true", "1")
    # Numbers are read as school mathematics writes them, the same rule as
    # int() and float() of text (docs/semantics.md, "Numbers from text").
    if kind == "number":
        if not NUMBER_TEXT.fullmatch(text):
            raise ValueError(f"'{text}' is not a number")
        value = float(text)
        if not math.isfinite(value):
            raise ValueError(f"'{text}' is outside the range of a number (binary64)")
        return value
    if not WHOLE_TEXT.fullmatch(text):
        raise ValueError(f"'{text}' is not a whole number")
    digits = text.strip(" \t\r\n").lstrip("+-").lstrip("0")
    if len(digits) > 19 or not -(2**63) <= int(text) < 2**63:
        raise ValueError(f"'{text}' is outside the range of a whole number (64 bits)")
    return int(text)


def read_rows(path, columns):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        records = csv.reader(stream, strict=True)
        header = next(records, [])
        if len(set(header)) != len(header) or set(header) != set(columns):
            raise ValueError(f"row 1: expected columns {', '.join(columns)}")
        indexes = [header.index(name) for name in columns]
        for row, fields in enumerate(records, 2):
            if len(fields) != len(header):
                raise ValueError(f"row {row}: expected {len(header)} fields")
            values = [row]
            for (name, kind), pos in zip(columns.items(), indexes):
                try:
                    values.append(convert(fields[pos], kind))
                except (ArithmeticError, ValueError) as error:
                    raise ValueError(f"row {row}, column {name}: {error}") from error
            yield values


def rounded(value, places):
    factor = 10.0 ** abs(places)
    scaled = value * factor if places >= 0 else value / factor
    nearest = math.copysign(round(checked(scaled)), scaled)
    return nearest / factor if places >= 0 else nearest * factor


OPERATIONS = {
    "+": operator.add, "-": operator.sub, "*": operator.mul, "**": math.pow,
    "/": operator.truediv, "%": operator.mod, "neg": operator.neg, "abs": abs,
    "==": operator.eq, "!=": operator.ne, "<": operator.lt, "<=": operator.le,
    ">": operator.gt, ">=": operator.ge, "not": operator.not_, "float": float,
    "clip": lambda x, lo, hi: min(max(x, lo), hi), "round": rounded,
    "hour": lambda t: datetime.fromisoformat(t).hour,
    "weekday": lambda t: datetime.fromisoformat(t).weekday(),
}


def calculate(op, *args):
    if op == "is_null":
        return args[0] is None
    if op == "if_else":
        return args[1] if args[0] else args[2]
    if op == "fill":
        return args[1] if args[0] is None else args[0]
    if op == "and":
        return False if False in args else None if None in args else True
    if op == "or":
        return True if True in args else None if None in args else False
    if None in args or (op in ("/", "%") and args[1] == 0):
        return None
    return checked(OPERATIONS[op](*args))


def pandas_steps(columns, rows, steps):
    import pandas as pd

    # Object columns preserve Python int64 endpoints, negative zero and null.
    frame = pd.DataFrame(rows, columns=["", *columns], dtype=object).set_index("")
    rejected = filtered = 0

    def evaluate(expr):
        op, _, *args = expr
        if op == "col":
            return frame[args[0]]
        if op == "lit":
            return pd.Series(args[0], index=frame.index, dtype=object)
        inputs = [evaluate(child) for child in args]
        values = []
        for row, *operands in zip(frame.index, *inputs):
            try:
                values.append(calculate(op, *operands))
            except (ArithmeticError, ValueError) as error:
                raise ValueError(f"line {line}, row {row}: {error}") from error
        return pd.Series(values, dtype=object, index=frame.index)

    for line, action, name, expr in steps:
        if action == "remove":
            frame = frame.drop(columns=[name])
            del columns[name]
        elif action in ("add", "fill"):
            frame[name] = evaluate(expr)
            columns[name] = expr[1]
        else:
            yes = evaluate(expr).eq(True)
            before = len(frame)
            frame = frame.loc[~yes if action == "drop" else yes]
            if action == "rule":
                rejected += before - len(frame)
            else:
                filtered += before - len(frame)
    return list(frame.itertuples(index=False, name=None)), rejected, filtered


def sqlite_steps(columns, rows, steps):
    from contextlib import closing
    import sqlite3

    with closing(sqlite3.connect(":memory:")) as db:
        return sql_steps(db, columns, rows, steps)


SQL_TYPES = {"int": "bigint", "number": "double precision", "time": "text",
             "bool": "boolean", "text": 'text COLLATE "C"'}


def postgres_steps(columns, rows, steps):
    import psycopg

    socket = os.environ.get("ALGODOWN_POSTGRES_SOCKET")
    if not socket or not os.path.isabs(socket) or "," in socket:
        raise ValueError("set ALGODOWN_POSTGRES_SOCKET to a local PostgreSQL socket directory")
    try:
        with psycopg.connect(host=socket, hostaddr="", port=5432, user="algodown",
                             dbname="postgres", connect_timeout=5) as db:
            return sql_steps(db, columns, rows, steps, postgres=True)
    except psycopg.Error as error:
        raise ValueError(str(error)) from error


def postgres_op(op, parts, args):
    x = parts[0]
    if op in ("+", "-", "*"):
        return f"({x} {op} {parts[1]})"
    if op == "/":
        return f"({x} / nullif({parts[1]}, 0))"
    if op == "%":
        y = parts[1]
        r = f"mod({x}, nullif({y}, 0))"
        return f"(CASE WHEN {r} != 0 AND ({r} < 0) <> ({y} < 0) THEN {r} + {y} ELSE {r} END)"
    if op == "**":
        return f"power({x}, {parts[1]})"
    if op == "neg":
        return f"(-{x})"
    if op == "abs":
        return f"abs({x})"
    if op == "float":
        return f"({x})::float8"
    if op == "clip":
        lo, hi = parts[1:]
        return (f"(CASE WHEN {x} IS NULL OR {lo} IS NULL OR {hi} IS NULL THEN NULL "
                f"ELSE least(greatest({x}, {lo}), {hi}) END)")
    if op == "round":
        places = args[1][2]
        factor = 10 ** abs(places)
        scale, undo = ("*", "/") if places >= 0 else ("/", "*")
        return f"(round({x} {scale} {factor}::float8) {undo} {factor}::float8)"
    if op == "hour":
        return f"extract(hour from ({x})::timestamp)::bigint"
    if op == "weekday":
        return f"(extract(isodow from ({x})::timestamp)::bigint - 1)"
    raise ValueError(f"unsupported PostgreSQL operation {op}")


def sql_steps(db, columns, rows, steps, postgres=False):
    # Use internal column numbers so even case-sensitive names and SQL keywords
    # are distinct. SQLite columns without affinity also retain negative zero.
    names = {name: f"v{i}" for i, name in enumerate(columns)}
    rejected = filtered = 0
    fields = ", ".join(["seq", *names.values()])
    if postgres:
        fields = ", ".join(["seq bigint", *(f"{names[k]} {SQL_TYPES[t]}" for k, t in columns.items())])
    db.execute(f"CREATE TEMP TABLE stage0 ({fields})")
    if postgres:
        with db.cursor().copy("COPY stage0 FROM STDIN") as copy:
            for row in rows:
                copy.write_row(row)
    else:
        markers = ", ".join(["?"] * (len(names) + 1))
        db.executemany(f"INSERT INTO stage0 VALUES ({markers})", rows)
    table = "stage0"
    functions = {}
    failures = []

    def sql(expr):
        op, _, *args = expr
        if op == "col":
            return names[args[0]]
        if op == "lit":
            if postgres:
                key = f"p{len(params)}"
                params[key] = args[0]
                return f"(%({key})s::{SQL_TYPES[expr[1]]})"
            params.append(args[0])
            return "?"
        # The PostgreSQL rounding scale comes from a checked literal.
        operands = args[:1] if postgres and op == "round" else args
        parts = [sql(child) for child in operands]
        if postgres and op == "==":
            op = "="
        if op in ("=", "==", "!=", "<", "<=", ">", ">=", "and", "or"):
            return f"({parts[0]} {op} {parts[1]})"
        if op == "not":
            return f"(NOT {parts[0]})"
        if op == "is_null":
            return f"({parts[0]} IS NULL)"
        if op == "if_else":
            return f"(CASE WHEN {parts[0]} THEN {parts[1]} ELSE {parts[2]} END)"
        if op == "fill":
            return f"coalesce({parts[0]}, {parts[1]})"
        if postgres:
            return postgres_op(op, parts, args)
        # SQLite's native rounding, '%' and automatic int-to-real overflow
        # conversions disagree with the language. Bind the typed operations.
        if op not in functions:
            def apply(row, *values):
                try:
                    return calculate(op, *values)
                except (ArithmeticError, ValueError) as error:
                    failures.append(f"line {line}, row {row}: {error}")
                    raise
            functions[op] = f"op{len(functions)}"
            db.create_function(functions[op], len(parts) + 1, apply)
        return f"{functions[op]}(seq, {', '.join(parts)})"

    for i, (line, action, name, expr) in enumerate(steps, 1):
        params = {} if postgres else []
        term = sql(expr)
        projection = names.copy()
        condition = ""
        if action == "remove":
            del columns[name], names[name], projection[name]
        elif action in ("add", "fill"):
            columns[name] = expr[1]
            names[name] = f"c{i}"
            projection[name] = f"{term} AS c{i}"
        else:
            condition = f" WHERE ({term}) IS " + ("NOT TRUE" if action == "drop" else "TRUE")
        # Materialise each step so a later filter cannot hide an earlier error.
        target = f"stage{i}"
        select = f"SELECT seq, {', '.join(projection.values())} FROM {table}{condition} ORDER BY seq"
        try:
            statement = f"CREATE TEMP TABLE {target} AS {select}"
            if postgres:
                with db.transaction():
                    db.execute(statement, params)
            else:
                db.execute(statement, params)
        except Exception as error:
            if postgres and getattr(error, "sqlstate", "") in ("22003", "2201F"):
                # Retry only on failure to identify the original CSV record.
                for (row,) in db.execute(f"SELECT seq FROM {table} ORDER BY seq"):
                    try:
                        with db.transaction():
                            db.execute(select.replace(f"FROM {table}", f"FROM (SELECT * FROM {table} WHERE seq = {row}) src"),
                                       params)
                    except Exception as cause:
                        raise ValueError(f"line {line}, row {row}: numerical overflow or domain error") from cause
            if failures:
                raise ValueError(failures[0]) from error
            raise ValueError(f"line {line}: {error}") from error
        if condition:
            loss = db.execute(f"SELECT (SELECT count(*) FROM {table}) - count(*) FROM {target}").fetchone()[0]
            if action == "rule":
                rejected += loss
            else:
                filtered += loss
        db.execute(f"DROP TABLE {table}")
        table = target
    records = db.execute(f"SELECT {', '.join(names.values())} FROM {table} ORDER BY seq")
    result = [[bool(v) if kind == "bool" and v is not None else v
               for v, kind in zip(row, columns.values())] for row in records]
    return result, rejected, filtered


def spark_steps(columns, rows, steps):
    from pyspark.sql import SparkSession, functions as F
    from pyspark.sql.types import BooleanType, DoubleType, LongType, StringType, StructType

    types = dict(bool=BooleanType(), int=LongType(), number=DoubleType(),
                 text=StringType(), time=StringType())
    schema = StructType().add("_seq", LongType(), False)
    names = {name: f"v{i}" for i, name in enumerate(columns)}
    for name, kind in columns.items():
        schema.add(names[name], types[kind])

    def expression(expr):
        op, kind, *args = expr
        if op == "col":
            return F.col(names[args[0]])
        if op == "lit":
            return F.lit(args[0]).cast(types[kind])
        parts = [expression(child) for child in args]
        x = parts[0]
        if op in ("==", "!=", "<", "<=", ">", ">="):
            return OPERATIONS[op](*parts)
        if op == "is_null":
            return x.isNull()
        if op == "if_else":
            return F.when(x, parts[1]).otherwise(parts[2])
        if op == "fill":
            return F.coalesce(*parts)
        if op == "and":
            return x & parts[1]
        if op == "or":
            return x | parts[1]
        if op == "not":
            return ~x
        if op == "float":
            return x.cast(types[kind])
        if op == "hour":
            return F.hour(x).cast(types[kind])
        if op == "weekday":
            return F.weekday(x).cast(types[kind])

        # Run checked arithmetic on workers. Spark's native rounding and
        # remainder rules differ for halfway values and negative operands.
        def apply(row, *values):
            try:
                return calculate(op, *values)
            except (ArithmeticError, ValueError) as error:
                raise ValueError(f"line {line}, row {row}: {error}") from error
        return F.udf(apply, types[kind])(F.col("_seq"), *parts)

    os.environ.setdefault("PYSPARK_PYTHON", sys.executable)
    os.environ.setdefault("SPARK_LOCAL_IP", "127.0.0.1")
    spark = (SparkSession.builder.master("local[2]").appName("algodown")
             .config("spark.ui.enabled", "false")
             .config("spark.driver.bindAddress", "127.0.0.1")
             .config("spark.sql.session.timeZone", "UTC")
             .config("spark.sql.shuffle.partitions", "2").getOrCreate())
    try:
        frame = spark.createDataFrame(rows, schema)
        rejected = filtered = 0
        count = len(rows)
        for i, (line, action, name, expr) in enumerate(steps, 1):
            if action == "remove":
                frame = frame.drop(names.pop(name))
                del columns[name]
            elif action in ("add", "fill"):
                term = expression(expr)
                columns[name] = expr[1]
                if name not in names:
                    names[name] = f"c{i}"
                frame = frame.withColumn(names[name], term).localCheckpoint(eager=True)
            else:
                test = F.coalesce(expression(expr), F.lit(False))
                frame = frame.filter(~test if action == "drop" else test)
                remaining = frame.count()
                if action == "rule":
                    rejected += count - remaining
                else:
                    filtered += count - remaining
                count = remaining
        return [list(row) for row in frame.orderBy("_seq").select(*names.values()).collect()], rejected, filtered
    finally:
        spark.stop()


def main(pipelines):
    parser = argparse.ArgumentParser(description="Prepare one table in source order.")
    parser.add_argument("--engine", choices=["pandas", "sqlite", "postgres", "spark"], default=os.getenv("ALGODOWN_ENGINE", "pandas"))
    parser.add_argument("--spec-path", type=Path)
    parser.add_argument("--dataset", choices=list(pipelines), required=len(pipelines) > 1, default=next(iter(pipelines)))
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    engines = {"pandas": pandas_steps, "sqlite": sqlite_steps, "postgres": postgres_steps, "spark": spark_steps}
    if args.engine not in engines:
        parser.error(f"unknown engine {args.engine}")
    source, line, plan = pipelines[args.dataset]
    base = args.spec_path.parent if args.spec_path else Path.cwd()
    columns = {name: expr[1] for _, op, name, expr in plan if op == "column"}
    steps = [step for step in plan if step[1] != "column"]
    def validate(expr):
        op, kind, *children = expr
        if args.engine == "postgres" and op == "%" and kind == "number":
            parser.error(f"line {step_line}: PostgreSQL does not support floating remainder")
        if op not in ("col", "lit"):
            for child in children:
                validate(child)

    for step_line, _, _, expr in steps:
        validate(expr)
    try:
        try:
            rows = list(read_rows(base / source, columns))
        except (OSError, ValueError, csv.Error) as error:
            raise ValueError(f"line {line}, {source}: {error}") from error
        rows, rejected, filtered = engines[args.engine](columns, rows, steps)
    except (ImportError, ValueError, ArithmeticError) as error:
        parser.error(f"{args.dataset} ({args.engine}): {error}")
    if args.json:
        lines = {name: n for n, op, name, _ in plan if op in ("add", "fill", "column") and name in columns}
        print(json.dumps(dict(dataset=args.dataset, columns=list(columns.items()), rows=rows, lines=lines,
                              rejected=rejected, filtered=filtered), ensure_ascii=False, allow_nan=False))
    else:
        writer = csv.writer(sys.stdout, lineterminator="\n")
        writer.writerow(columns)
        writer.writerows(rows)
