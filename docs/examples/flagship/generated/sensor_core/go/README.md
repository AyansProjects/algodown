# algodown-sensor-core · go

Version `0.1.0-alpha.1`. Generated from `sensor_core.md`.

## Public API

`Score(raw, coefficients)` starts a fresh batch. Supply the readings in
sample order and use `[-0.35, 1.02, 0.0004]` for the shared calibration.
The three outputs are calibrated readings, drift scores and boolean alerts,
in that order. Each output has one entry per reading.

The score starts at zero and takes 5% of the current absolute residual
from 25.0 and 95% of the previous score. An alert requires ten consecutive
scores above 0.75. A score of 0.75 or below resets the count.

Import `sensor "algodown-sensor-core"`. Call `sensor.Score` with
two `[]float64` slices. Check the returned error before using
`V0()`, `V1()` and `V2()` on the result. Read the error with `err.Error()`.
Go names the module in `go.mod`. The untagged version is in `manifest.json`.

An empty batch reports `EmptyInput`. A coefficient count other than three
reports `InvalidCoefficients`. NaN or infinity in either list reports
`NonFiniteInput`. No partial result is returned on these errors.

## Run the tests

From this package directory run

```sh
go test -count=1 -v ./...
```

The tests read `test_vectors.csv` and check both numeric columns to an
absolute tolerance of 1e-9 and each alert exactly. Code is MIT licensed.
The synthetic CSV is dedicated to the public domain under CC0-1.0.

The Algodown runtime is MIT licensed. User programs and generated code belong to
the user, subject to third-party notices where they apply.
