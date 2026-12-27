---
project: meters
---

# How much electricity did each person use?

1. Read the [meter records](readings.csv) in file order.
2. Reject a missing meter name or a negative headcount.
3. Keep readings below 400 kWh.
4. Divide the reading by the headcount. Leave the answer blank when
   nobody was present.

## Data: readings

- source: `readings.csv`

| column | type | rule |
|---|---|---|
| meter | text | required |
| people | int | >= 0 |
| kwh | number | |

1. Keep rows where `kwh < 400`.
2. Add `per_person` = `kwh / people`.

## Output

```text
meter,people,kwh,per_person
B,2,9.0,4.5
A,0,6.0,
B,2,9.0,4.5
```

Not in this release. This is a [test input](../parity.py).

The two identical readings are separate observations. One row failed
validation. Two others failed the filter because the reading was missing
or exactly 400. The empty building survived the filter.
