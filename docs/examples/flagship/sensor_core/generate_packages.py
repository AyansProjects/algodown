"""Generate all four E4 source packages from one checked library. MIT."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
SPEC = HERE.with_suffix(".md")
NAME = "algodown-sensor-core"
VERSION = "0.1.0-alpha.1"
TARGETS = {
    "python": ("test_sensor.py", "python3 -m unittest -v test_sensor", """Import `Score` from `sensor_core`.
Pass two lists of floats. Unpack the returned tuple into three lists.
Catch `sensor_core.MdcError` and read its `message`."""),
    "typescript": ("sensor.test.mjs", "node build.mjs && node --test sensor.test.mjs", """Use Node 24 or newer. Import `Score` from `./sensor_core.ts` in the
source tree or from `algodown-sensor-core` in a built package.
Pass two `number[]` arrays. Read `v0`, `v1` and `v2` on the result.
A thrown `MdcError` carries the error in `message`."""),
    "go": ("sensor_test.go", "go test -count=1 -v ./...", """Import `sensor "algodown-sensor-core"`. Call `sensor.Score` with
two `[]float64` slices. Check the returned error before using
`V0()`, `V1()` and `V2()` on the result. Read the error with `err.Error()`.
Go names the module in `go.mod`. The untagged version is in `manifest.json`."""),
    "rust": ("tests/sensor.rs", "cargo test --offline -- --nocapture --test-threads=1", """Import `algodown_sensor_core::Score`. Pass two `&[f64]` slices.
On `Ok`, use the vectors in `v0`, `v1` and `v2`. On `Err`, read the
string in `message`."""),
}


def write(path, text):
    path.write_text(text.rstrip() + "\n", encoding="utf-8", newline="\n")


def manifest(path, data):
    write(path, json.dumps(data, indent=2))


def package(compiler, target, out):
    test, command, api = TARGETS[target]
    subprocess.run([compiler, "build", SPEC, "--library", "--target", target, "-o", out], check=True)
    metadata = dict(name=NAME, version=VERSION, license="MIT")
    manifest(out / "manifest.json", dict(metadata, target=target, vectors="CC0-1.0"))
    if target == "python":
        write(out / "pyproject.toml", f"""[build-system]
requires = ["setuptools>=77"]
build-backend = "setuptools.build_meta"

[project]
name = "{NAME}"
version = "{VERSION}"
readme = "README.md"
license = "MIT"
requires-python = ">=3.11"

[tool.setuptools]
py-modules = ["sensor_core"]

[tool.setuptools.data-files]
"share/{NAME}" = ["test_sensor.py", "test_vectors.csv", "manifest.json", "CHANGELOG.md", "README.md"]""")
    elif target == "typescript":
        manifest(out / "package.json", dict(metadata, type="module", private=True,
                 exports={"types": "./sensor_core.ts", "default": "./sensor_core.js"},
                 engines={"node": ">=24"}, scripts={"build": "node build.mjs", "test": command}))
        write(out / "build.mjs", """// Source: sensor_core.md
// Node runs the source tests directly. Ship JavaScript for imports from node_modules.
import { readFileSync, writeFileSync } from "node:fs";
import { stripTypeScriptTypes } from "node:module";
for (const name of ["mdc", "sensor_core"]) {
  const source = readFileSync(name + ".ts", "utf8").replace('from "./mdc.ts"', 'from "./mdc.js"');
  writeFileSync(name + ".js", stripTypeScriptTypes(source));
}""")
    elif target == "rust":
        write(out / "Cargo.toml", f"""[package]
name = "{NAME}"
version = "{VERSION}"
edition = "2021"
license = "MIT"
publish = false

[lib]
path = "lib.rs" """)
    elif (out / "go.mod").read_text().splitlines()[0] != "module " + NAME:
        raise ValueError("unexpected Go module path")

    shutil.copyfile(ROOT / "LICENSE", out / "LICENSE")
    shutil.copyfile(HERE / "test_vectors.csv", out / "test_vectors.csv")
    (out / test).parent.mkdir(exist_ok=True)
    shutil.copyfile(HERE / "tests" / Path(test).name, out / test)
    write(out / "CHANGELOG.md", f"""# Changelog

## {VERSION}

Initial calibration and drift scoring library with shared vector tests.""")
    write(out / "README.md", f"""# {NAME} · {target}

Version `{VERSION}`. Generated from `sensor_core.md`.

## Public API

`Score(raw, coefficients)` starts a fresh batch. Supply the readings in
sample order and use `[-0.35, 1.02, 0.0004]` for the shared calibration.
The three outputs are calibrated readings, drift scores and boolean alerts,
in that order. Each output has one entry per reading.

The score starts at zero and takes 5% of the current absolute residual
from 25.0 and 95% of the previous score. An alert requires ten consecutive
scores above 0.75. A score of 0.75 or below resets the count.

{api}

An empty batch reports `EmptyInput`. A coefficient count other than three
reports `InvalidCoefficients`. NaN or infinity in either list reports
`NonFiniteInput`. No partial result is returned on these errors.

## Run the tests

From this package directory run

```sh
{command}
```

The tests read `test_vectors.csv` and check both numeric columns to an
absolute tolerance of 1e-9 and each alert exactly. Code is MIT licensed.
The synthetic CSV is dedicated to the public domain under CC0-1.0.

The Algodown runtime is MIT licensed. User programs and generated code belong to
the user, subject to third-party notices where they apply.""")
    print(f"Generated {target} package at {out}", flush=True)


def generate(compiler, destination):
    destination.mkdir(parents=True, exist_ok=False)
    for target in TARGETS:
        package(compiler, target, destination / target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True, help="new directory for inspection copies")
    args = parser.parse_args()
    generate(args.compiler.resolve(), args.output)
