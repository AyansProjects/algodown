---
project: hvac_energy
version: 0.1
---

# Not in this release

HVAC energy forecasting. This design fixture is expected to fail the remote-source check.
See the [grammar test](../../grammar.sh).

The [local data test](../parity.py) extracts the Data section
and omits the remote source. It does not exercise training or serving.



## Data: readings

Hourly meter readings joined with the building management system.

- source: `data/readings.csv`
- source on spark: `main.energy.readings`

| column         | type   | rule      |
|----------------|--------|-----------|
| building_id    | text   | required  |
| ts             | time   | required  |
| outdoor_temp_c | number | -40..50   |
| occupancy      | int    | >= 0      |
| kwh            | number | >= 0      |

Cleaning and features:

- fill `occupancy` with `0`
- keep rows where `kwh < 400`
- add `hour` = `hour(ts)`
- add `is_weekend` = `weekday(ts) >= 5`
- add `cooling_deg` = `clip(outdoor_temp_c - 18, 0, 40)`
- add `heating_deg` = `clip(16 - outdoor_temp_c, 0, 40)`
- add `occ_per_deg` = `occupancy / (cooling_deg + heating_deg)`

## Model: energy_automl

Gradient-boosted baseline found by FLAML within a fixed time budget.

- predict `kwh` from **readings**
- features: `hour`, `is_weekend`, `cooling_deg`, `heating_deg`, `occupancy`, `building_id`
- task: regression
- engine: flaml
- budget: 20s
- metric: r2
- holdout: last 20% by `ts`

## Model: energy_nn

A small neural network on the same features, for comparison.

- predict `kwh` from **readings**
- features: `hour`, `is_weekend`, `cooling_deg`, `heating_deg`, `occupancy`
- task: regression
- engine: tensorflow
- epochs: 25
- holdout: last 20% by `ts`
- network:
  - dense 64 relu
  - dropout 0.1
  - dense 32 relu

## API

- `POST /predict/energy` → **energy_automl**
- `POST /predict/energy-nn` → **energy_nn**

## Webhook: high_load

Facilities want a heads-up before an expensive hour.

When **energy_automl** predicts `prediction > 100 and occupancy > 0`:

- POST to `env.ALERT_URL`
- retry 3 times, backoff 1s
