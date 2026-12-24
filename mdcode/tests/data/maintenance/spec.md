---
project: predictive_maintenance
version: 0.1
---

# Not in this release

Predictive maintenance. This design fixture is expected to fail the remote-source check.
See the [grammar test](../../grammar.sh).


## Data: sensors

Hourly readings from the plant historian.

- source: `data/sensors.csv`
- source on spark: `main.plant.sensor_hourly`

| column              | type   | rule                   |
|---------------------|--------|------------------------|
| machine_id          | text   | required               |
| ts                  | time   | required               |
| machine_type        | text   | one of press, lathe, mill |
| temperature_c       | number | -20..200               |
| vibration_mm_s      | number | >= 0                   |
| pressure_bar        | number | 0..50                  |
| rpm                 | number | >= 0                   |
| hours_since_service | number | >= 0                   |
| failure_24h         | int    | 0..1                   |

Cleaning and features:

- fill `vibration_mm_s` with `0`
- keep rows where `rpm > 0`
- add `temp_over_80` = `clip(temperature_c - 80, 0, 120)`
- add `vibration_log` = `log(vibration_mm_s + 1)`
- add `service_overdue` = `hours_since_service > 500`
- add `load` = `rpm * pressure_bar / 1000`
- add `night_shift` = `hour(ts) < 6 or hour(ts) >= 22`

## Model: failure_nn

- predict `failure_24h` from **sensors**
- features: `temperature_c`, `temp_over_80`, `vibration_log`, `pressure_bar`, `rpm`, `hours_since_service`, `service_overdue`, `load`, `night_shift`
- task: classification
- engine: tensorflow
- epochs: 12
- holdout: last 20% by `ts`
- network:
  - dense 32 relu
  - dropout 0.1
  - dense 16 relu

## API

- `POST /predict/failure` → **failure_nn**

## Webhook: maintenance_ticket

When **failure_nn** predicts `prediction == 1 and service_overdue`:

- POST to `env.ALERT_URL`
- retry 3 times, backoff 1s
