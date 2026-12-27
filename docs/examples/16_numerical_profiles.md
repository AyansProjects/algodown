---
project: add_measurements
language: c
profile: exact
---

# Does the order of addition matter?

Add nine readings. Two large values cancel. The smaller readings add up
to 18.5 on paper. In binary64 arithmetic, adding 1 to 10¹⁶ rounds back
to 10¹⁶. The result depends on which values meet first.

## Main

1. Let *readings* be [1e16, 1.0, -1e16, 1.0, 3.0, 2.0, 4.0, 8.0, -0.5].
2. Let *total* be 0.0.
3. For each *reading* in *readings*:
   1. Increase *total* by *reading*.
4. Print "In order:", *total*.
5. For each *workers* in [1, 2, 4]:
   1. Let *paired* be parallel sum(*readings*, *workers*).
   2. Print "Pairwise with {*workers*}:", *paired*.

## Output

```text
In order: 17.5
Pairwise with 1: 16.5
Pairwise with 2: 16.5
Pairwise with 4: 16.5
```

## Trace the pairs

The first pass adds neighbours and carries the final reading forward.
The next pass repeats the same rule until a single value remains.

| Pass | Values still to add |
|---|---|
| 1 | 10¹⁶, −10¹⁶, 5, 12, −0.5 |
| 2 | 0, 17, −0.5 |
| 3 | 17, −0.5 |
| 4 | 16.5 |

The sequential loop loses one unit and the pairwise tree loses two. The
tree gives the same answer for each worker count because the pairs stay
fixed. Both profiles use this tree today. The C and C++ packs can schedule
independent pairs concurrently when built with OpenMP.

## Try both profiles

From the repository root with the C and C++ packs installed, run

```sh
algodown/build/algodown test docs/examples/16_numerical_profiles.md --target c cpp
algodown/build/algodown test docs/examples/16_numerical_profiles.md --target c cpp --profile fast
```

See [Numerical profiles](../language.md#numerical-profiles) for a multiply-add
example where the two profiles give different answers.
