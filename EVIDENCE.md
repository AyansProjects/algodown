# Evidence

How to check each claim in the [README](README.md). Every row links to a [public CI](.github/workflows/ci.yml) job or
to a worked example that you can run again.

**Public CI first passed on 27 December 2026**, in [this run](https://github.com/AyansProjects/algodown/actions/runs/52179866309).
It runs all of Tier 1, and a Tier 2 target only where the machine has its tools. The log names the ones it skipped. The
results in the worked examples come from the project's own machines, and nobody outside the project has repeated them.

| Claim | Check |
|---|---|
| One spec becomes tested code in multiple languages | CI: `conformance` |
| Count even prints `Even numbers: 3` in C, Python and JavaScript | CI: `docs` runs the README and the [tutorial](docs/tutorial.md) |
| Numbered English steps are a fixed grammar; open-ended English is rejected | CI: `docs` replays every example in the [English grammar](docs/english-grammar.md) |
| An error names the line, a stable code and a hint | CI: `docs` replays the [diagnostic gallery](docs/diagnostics.md) |
| Generated Python, Octave and C agree on the mixed-pixel example, and match NumPy closely | [Report](docs/examples/flagship/hyperspectral_fcls/results.json) · [Run it again](docs/examples/flagship/hyperspectral_fcls/README.md) · CI: `flagship` |
| Generated Python, Go and JavaScript agree on all 1,200 forecasts | [Report](docs/examples/flagship/theta_tourism_monthly/results.json) · [Run it again](docs/examples/flagship/theta_tourism_monthly/README.md) · CI: `flagship` |
| Four sensor packages pass 1,000 shared test vectors | [Report](docs/examples/flagship/sensor_core/results.json) · [Run it again](docs/examples/flagship/sensor_core/README.md) · CI: `flagship` |
| The largest difference between targets in the three worked examples is 0 | [Report](docs/examples/flagship/differential.json) |
| The committed worked-example code is what the compiler generates | CI: `flagship` generates it twice and compares every byte |
| Release archives hold what they should and run | CI: `packages` |
| Runs on Linux, macOS and Windows | CI: `docs` and `conformance` on Linux and macOS, and `windows` |

The reports keep the hashes of the code they measured, which can be older than the current code.
