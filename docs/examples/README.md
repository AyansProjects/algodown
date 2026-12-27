# Examples

Every example is a complete spec with the answer it should print. Build the compiler and the C pack as in the
[tutorial](../tutorial.md), then run one from the repository root:

```sh
algodown/build/algodown test docs/examples/03_control_flow.md --target c -o algodown/build/examples
```

## The language

| Example | Shows | Checked locally |
|---|---|---|
| [01 Hello, world](01_hello_world.md) | a spec's shape: front matter, prose, `## Main` | C |
| [02 Variables and types](02_variables_and_types.md) | whole numbers, text, lists, tables, sets, missing values and formatted messages | C |
| [03 Control flow](03_control_flow.md) | choosing a grade, skipping even numbers and handling each case of an enum | C |
| [04 Functions](04_functions.md) | input tables, default arguments, pairs, recursion, generic functions and changing a list | C |
| [05 Functions as values](05_functions_as_values.md) | lambdas, closures, functions that take and return functions (instead of nested `def`) | C |
| [06 Classes and records](06_classes.md) | fields with rules, methods, static methods, records with operators | C |
| [07 OOP principles](07_oop_principles.md) | encapsulation, inheritance, polymorphism, abstraction, interfaces, generic classes, composition | C |
| [08 Errors](08_errors.md) | `raise`, `try`/`except`, field rules that reject bad values | C |
| [09 Text and collections](09_text_and_collections.md) | string methods, counting with a dict, sets, sorting, formatting | C |
| [10 Standard library](10_standard_library.md) | `use: linalg`: least squares with library functions | C |
| [14 Written in English](14_written_in_english.md) | input tables, *Gives*, numbered steps and maths | C |
| [15 Count even numbers](15_count_even.md) | numbered English steps, a loop and a branching condition | C, Python, JavaScript, Bash |
| [16 Does the order of addition matter?](16_numerical_profiles.md) | trace a sum in pairs and change the worker count | C, C++ |
| [17 How many jars and bottles?](17_deliveries.md) | match two tables by box kind, sum over shops and double each entry | Tier 1 and Tier 2, exact |


## Algorithms

[Seventeen classic algorithms](algorithms/README.md), from searching a list to shortest paths and dynamic programming.

## Flagship examples

Three larger specs, each with generated code to read and a script that repeats the measurements.

- [Mixed pixels](flagship/hyperspectral_fcls.md): material fractions from noisy spectra, in Python, C and GNU Octave.
  [Run it](flagship/hyperspectral_fcls/README.md)
- [Tourism forecasts](flagship/theta_tourism_monthly.md): 24 months for 50 series, in Python, Go and JavaScript.
  [Run it](flagship/theta_tourism_monthly/README.md)
- [Sensor drift](flagship/sensor_core.md): one library as Python, TypeScript, Go and Rust packages.
  [Run it](flagship/sensor_core/README.md)
