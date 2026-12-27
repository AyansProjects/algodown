# Reproduce the sensor package checks

Read [the algorithm](../sensor_core.md) and [the recorded results](results.json), which
include build commands, tool versions and exit codes.

## Check the inspection copies

From the repository root, use a C11 toolchain, Python 3.11 or newer with pip and
setuptools 77 or newer, Node.js 24 or newer with npm, Go 1.22 or newer and
Rust with Cargo. The checks work in temporary directories.

```sh
sh algodown/tests/flagship.sh
```

The script picks a Python itself. Set `PYTHON` to choose another.

For a Python source zip in place of the wheel, use Python 3.12 or newer
with `sh algodown/tests/flagship.sh --source-zip`.
Neither command installs a package. By default the report replaces
[results.json](results.json). Pass `--evidence PATH` to keep a separate report.

On Windows x64, `python -B algodown/tests/sensor_core.py --compiler algodown\build\algodown.exe --source-zip`
passed for all four packages with CPython 3.14, Node 26, Go 1.27 and Rust 1.100. The regenerated packages
matched these copies.
The tutorial step in `flagship.sh` needs a POSIX shell and was not run there.

The script first checks the count-even tutorial. It then regenerates
the [CSV](test_vectors.csv) and [four source packages](../generated/sensor_core/)
and compares every file against the inspection copies. The compiler emits
the library code. The [package generator](generate_packages.py) adds native
manifests, documentation, a licence, a changelog and the [unit tests](tests/).

The tests call `Score` on all readings in one batch. The calibrated values
and scores must be within `1e-9` absolute error of the reference. Every alert
must agree exactly. Additional tests cover the three error names, the strict
threshold, the tenth consecutive sample and a return below threshold.

## Inspect the data

[generate_vectors.py](generate_vectors.py) uses seed `20261212` to alternate
settled readings, short excursions and sustained drift. It computes the
reference in decimal arithmetic with a zero initial score. The source spec
uses binary floating point.

To write a new source tree for inspection using an existing compiler and
the four installed packs, choose an unused output path.

```sh
python3 -B docs/examples/flagship/sensor_core/generate_packages.py \
    --compiler algodown/build/algodown --output algodown/build/sensor-inspection
```

The spec, scripts, tests and generated library code use the [MIT licence](../../../../LICENSE).
The original synthetic `test_vectors.csv` and its package copies are
dedicated to the public domain under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/).
