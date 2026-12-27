# Forecast 24 months from a fixed point in time

[Read the spec](../theta_tourism_monthly.md) · [Python](../generated/theta_tourism_monthly/python/theta_tourism_monthly.py) · [Go](../generated/theta_tourism_monthly/go/main.go) · [JavaScript](../generated/theta_tourism_monthly/javascript/theta_tourism_monthly.js)

Suppose you know the monthly visitor counts up to today. How would you
check what three versions of the same program predict for the next two
years? Here we move “today” back by 24 months. That gives us real
observations to compare with the forecasts.

## Run it offline

From the repository root, use a POSIX shell with a C11 compiler available
as `cc`, Python 3.10 or later, Go 1.22 or later and Node.js.
This command writes a separate report and keeps the [recorded one](results.json).

```sh
python3 -B algodown/tests/theta_tourism_monthly.py --evidence algodown/build/theta-local.json
```

Check the exit code before reading the report. An older report can survive
a failed run. The [runner](../../../../algodown/tests/theta_tourism_monthly.py)
checks the [CSV](tourism_monthly_50.csv) against its recorded SHA256, builds
the compiler and three packs, and compares fresh output with the inspection
copies. Each program reads only the training observations. The runner
keeps the answers separate until scoring.

## Read the results

In the [recorded run](results.json) on Linux x64 under WSL 2,
each program wrote 1,200 forecasts. The largest absolute difference between
any two programs was **0**. Each pair must agree at every series and horizon
within the larger of `1e-9` and `1e-6 × max(|a|, |b|)`.
An earlier run on macOS ARM64 printed the same forecasts byte for byte.
On Windows x64 the three programs gave the same scores and again differed by **0**.
The runner itself needs a POSIX shell.

The same run gave **19.6651% mean sMAPE** and **1.2136 median MASE** on
each target. These numbers measure errors against the hidden observations.
Agreement between programs alone tells you nothing about those errors.

- **sMAPE** expresses error as a percentage. For each month take
  `200 × |actual − forecast| / (|actual| + |forecast|)`. Count two zeros as
  zero error. Average the 24 percentages per series, then average the 50
  series scores.
- **MASE** measures error in units of seasonal change. Divide each series’
  mean absolute forecast error by the mean absolute difference between
  observations 12 months apart in its training period. A zero denominator
  stops the check. Report the median of the 50 ratios.

The JSON also records one elapsed time per process, including startup,
input and output. The times exclude compilation and scoring.

## Follow one series

1. Read the rows for `T1` in the CSV. Months start at 1. The last 24
   have `is_test=1`. Every earlier row has `is_test=0`. The program fits
   once and never updates its estimates with a hidden observation.
2. Follow `seasonal_factors` in the spec. Two adjacent 12-month averages
   give a centred trend estimate. Average the ratios of observations to
   trend for each seasonal position, then scale the factors to average one.
3. Divide by the seasonal factors. Fit a straight line to the adjusted
   values and keep its slope `b`. Initialise the smoothing level with the
   first adjusted value. Try every alpha from 0.01 to 0.99 in steps of
   0.01. Minimise the sum of squared one-step errors, taking the smaller
   alpha in a tie.
4. For training length `n`, final level `L`, chosen alpha `a` and horizon
   `h` from 1 through 24, the adjusted forecast is
   `L + (b / 2) × (h − 1 + (1 − (1 − a)^n) / a)`. Restore the factor for
   that future month. A separate check
   fitted the two Theta lines explicitly and compared every forecast.

## Rebuild the subset

The [source record](https://zenodo.org/records/4656096) identifies
`tourism_monthly_dataset.zip`. Its MD5 is `7b9a152b2736aff87bb5155f6a650693`. The [extractor](fetch_data.py)
orders series names by ASCII bytes, keeping the first 50 with at least
120 months. For example, `T10` precedes `T2`. It keeps the original value
strings and writes one row per month with LF endings.

If you already have the ZIP, put it in `algodown/build/` and run this offline.

```sh
example=docs/examples/flagship/theta_tourism_monthly
python3 -B "$example/fetch_data.py" --archive algodown/build/tourism_monthly_dataset.zip --output algodown/build/rebuilt.csv
cmp algodown/build/rebuilt.csv "$example/tourism_monthly_50.csv"
```

Only the following alternative contacts Zenodo. It checks the DOI, title,
lead author, licence, filename, declared size and checksum before fetching
the ZIP, then checks the downloaded bytes before extracting the data.

```sh
example=docs/examples/flagship/theta_tourism_monthly
mkdir -p algodown/build
python3 -B "$example/fetch_data.py" --download --output algodown/build/rebuilt.csv
cmp algodown/build/rebuilt.csv "$example/tourism_monthly_50.csv"
```

## Attribution

Tourism Monthly Dataset, Godahewa et al., Monash Time Series Forecasting Archive, Zenodo DOI 10.5281/zenodo.4656096, licensed under CC BY 4.0. Subset extracted and reformatted for Algodown examples.

[Data licence](https://creativecommons.org/licenses/by/4.0/) ·
[Third-party notices](../../../../THIRD_PARTY_NOTICES.md#tourism-monthly-forecasting-example) ·
[MIT licence for the example code](../../../../LICENSE)
