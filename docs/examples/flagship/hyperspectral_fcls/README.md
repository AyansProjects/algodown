# Recover four material fractions from a mixed pixel

[Read the algorithm](../hyperspectral_fcls.md) · [Inspect Python](../generated/hyperspectral_fcls/python/hyperspectral_fcls.py) · [Inspect Octave](../generated/hyperspectral_fcls/matlab/Program.m) · [Inspect C](../generated/hyperspectral_fcls/c/hyperspectral_fcls.c)

A sensor measures a spectrum, but a researcher wants the proportion of each
material that contributed to it. This example starts with known fractions,
mixes the reference spectra, adds noise and asks three programs to recover
the fractions. Only the scorer gets to see the answers.

Two questions matter. How close are the estimates to the hidden fractions?
How closely do the different implementations agree with each other?

## Run the experiment

From the repository root, use a POSIX shell, a C11 compiler available as
`cc`, Python with NumPy and GNU Octave available as `octave-cli`.
This command writes a separate report and keeps the [recorded one](results.json).

```sh
python3 -B algodown/tests/hyperspectral_fcls.py --evidence algodown/build/fcls-local.json
```

The [runner](../../../../algodown/tests/hyperspectral_fcls.py) builds a fresh
compiler and three packs. In a temporary folder it generates the data, checks it
against the hashes in [metadata.json](metadata.json), and generates the source files,
which must match this checkout byte for byte.
Each solver runs in its own folder with just the two input CSVs and its
program files. The runner compares all estimated fractions and writes a
report only after all checks pass. An earlier report at the same path
can survive a failed run, so check the exit code.

## Inspect one pixel with Python

This shorter exercise uses an already generated program and the Python
standard library. It first generates the data, about 2.7 MB. Run it from the repository root.

```sh
(
    set -e
    example=$PWD/docs/examples/flagship
    scene=$(mktemp -d)
    trap 'rm -rf "$scene"' EXIT
    python3 -B "$example/hyperspectral_fcls/generate_data.py" "$scene/data"
    cd "$scene/data"
    python3 -B "$example/generated/hyperspectral_fcls/python/hyperspectral_fcls.py" > estimates.csv
    head -1 estimates.csv
    head -1 true_abundances.csv
)
```

The first row contains four estimates in the same material order as the
four entries in the second row. The second material dominates this pixel.
Compare the two rows before looking at the aggregate scores.

## What passed locally

[Recorded measurements](results.json)

| Implementation | Abundance RMSE | Mean angle (rad) | Worst sum error | Minimum fraction | Wall time (s) |
|---|---:|---:|---:|---:|---:|
| Generated Python | 0.00633822 | 0.03047176 | 2.22 × 10⁻¹⁶ | 0 | 0.526 |
| Generated MATLAB code under GNU Octave | 0.00633822 | 0.03047176 | 2.22 × 10⁻¹⁶ | 0 | 138.840 |
| Generated C | 0.00633822 | 0.03047176 | 2.22 × 10⁻¹⁶ | 0 | 0.107 |
| Handwritten NumPy | 0.00633822 | 0.03047176 | 2.22 × 10⁻¹⁶ | 0 | 0.299 |
| Acceptance limits | ≤ 0.05 | ≤ 0.05 | ≤ 10⁻⁶ | ≥ −10⁻⁹ | No limit |

The maximum absolute difference between any two generated results was
**0** against a limit of 10⁻⁶. The largest difference from the independent
NumPy implementation was about 3.47 × 10⁻¹⁵. The measurements still contain
noise, so identical estimates can differ from the true fractions.

Each time is a single local wall-clock measurement on Linux x64 under
WSL 2. It includes process startup, reading the CSVs and
writing results. Compilation and scoring are excluded. The NumPy baseline
finished sooner than the generated Python on this run. GNU Octave executed
the scalar loops. No timing is a performance guarantee.

An earlier run on macOS ARM64 printed the same estimates byte for byte in all
four programs.

On Windows x64, MATLAB R2026a ran the same generated MATLAB code on the same
two CSVs. Its 2000 rows were byte for byte those of the generated Python and C
(built with MSVC); NumPy differed by at most 3.5 × 10⁻¹⁵.

## How to read the scores

- **Abundance RMSE** is the square root of the mean squared error over
  all pixels and all four fractions. The reference is the hidden truth.
- **Spectral angle** compares a measured spectrum with the one reconstructed
  from its estimated fractions. Divide their dot product by both vector
  lengths, clamp the cosine to [−1, 1], take the inverse cosine in radians
  and average over pixels.
- **Feasibility** uses the worst absolute deviation of any row sum from one
  and the smallest individual estimate. An average could hide a bad pixel.
- **Agreement** uses the largest absolute difference at any matching pixel
  and material, separately for every pair of implementations.

The [Algodown spec](../hyperspectral_fcls.md) precomputes the Gram matrix.
The [NumPy baseline](baseline_numpy.py) calculates the residual directly
for all pixels together and projects using sorted prefix sums. Both use a
uniform start, step size $1/\|E\|_F^2$ and exactly 500 projected gradient
updates. Neither solver stops early.

## How the scene is made

The [generator](generate_data.py) uses seed `20261212` and 40-digit decimal
arithmetic. Each of the four synthetic reference spectra has two broad
peaks. Each pixel has independent Dirichlet(1,1,1,1) fractions generated
by normalising four exponential draws. The 50 × 40 layout gives the row
order. It introduces no spatial correlation.

The generator draws Gaussian noise using the polar method, then scales
the entire noise array once to give 30 dB over the whole scene. The
runner recomputes the ratio from the stored arrays using
$10\log_{10}(\sum S^2/\sum (Y-S)^2)$, where $S$ is the clean signal and
$Y$ the noisy measurement. Individual pixels can have different noise levels.

The data is generated, not stored. The generator writes these files.

| File | Contents |
|---|---|
| `endmembers.csv` | 60 bands × 4 materials |
| `pixels.csv` | 2,000 measured pixels × 60 bands |
| `true_abundances.csv` | 2,000 known mixtures × 4 fractions |
| [metadata.json](metadata.json) | Scene parameters, order, licence and CSV hashes |

All CSVs are headerless. To generate only the data, choose a new directory.

```sh
python3 -B docs/examples/flagship/hyperspectral_fcls/generate_data.py algodown/build/fcls-scene
```

This controlled example assumes known spectra and linear mixing. It cannot
establish accuracy with unknown materials, nonlinear scattering or a real
instrument.

The synthetic data is dedicated to the public domain
under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/).
The spec, generator, baseline and verification code use the
[MIT licence](../../../../LICENSE). Keep runtime notices with generated code.
See [third-party notices](../../../../THIRD_PARTY_NOTICES.md).
