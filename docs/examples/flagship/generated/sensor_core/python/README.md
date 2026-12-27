# algodown-sensor-core · python

Version `0.1.0-alpha.1`. Generated from `sensor_core.md`.

## Public API

`Score(raw, coefficients)` starts a fresh batch. Supply the readings in
sample order and use `[-0.35, 1.02, 0.0004]` for the shared calibration.
The three outputs are calibrated readings, drift scores and boolean alerts,
in that order. Each output has one entry per reading.

The score starts at zero and takes 5% of the current absolute residual
from 25.0 and 95% of the previous score. An alert requires ten consecutive
scores above 0.75. A score of 0.75 or below resets the count.

Import `Score` from `sensor_core`.
Pass two lists of floats. Unpack the returned tuple into three lists.
Catch `sensor_core.MdcError` and read its `message`.

An empty batch reports `EmptyInput`. A coefficient count other than three
reports `InvalidCoefficients`. NaN or infinity in either list reports
`NonFiniteInput`. No partial result is returned on these errors.

## Run the tests

From this package directory run

```sh
python3 -m unittest -v test_sensor
```

The tests read `test_vectors.csv` and check both numeric columns to an
absolute tolerance of 1e-9 and each alert exactly. Code is MIT licensed.
The synthetic CSV is dedicated to the public domain under CC0-1.0.

The Algodown runtime is MIT licensed. User programs and generated code belong to
the user, subject to third-party notices where they apply.
