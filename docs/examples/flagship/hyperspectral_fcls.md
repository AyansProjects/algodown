---
project: hyperspectral_fcls
algodown: 0.1
profile: exact
---

# Estimate the composition of a mixed pixel

SPDX-License-Identifier: MIT

A pixel has 60 measured values, one for each spectral band. Imagine four
materials with known spectra. What fraction of the pixel does each one
occupy? Each fraction must be nonnegative and together they must sum to one.

For a measured spectrum $y = E a + n$, minimise $\frac12\|E a-y\|_2^2$
over those fractions. This is fully constrained least squares (FCLS).
The [synthetic scene](hyperspectral_fcls/README.md) contains 50 rows
of 40 pixels. The solver reads two numeric CSV files in the working directory.

| File | Rows | Values per row |
|---|---|---|
| endmembers.csv | 60 bands | 4 reference reflectances |
| pixels.csv | 2,000 pixels in row-major order | 60 measured reflectances |

1. Compute the symmetric matrix $G = E^T E$ once. Its trace is $\|E\|_F^2$.
2. For each pixel compute $b = E^T y$. Begin with four equal fractions.
3. Take a gradient step $z = a - (G a-b)/\mathrm{trace}(G)$.
4. Sort a copy of the four coordinates. Find the threshold $t$ for which
   the sum of $\max(z_i-t,0)$ is one. Start with all four coordinates.
   If a coordinate lies below the threshold, discard the smallest and
   recompute the threshold on the remaining coordinates. This gives
   the Euclidean projection onto the probability simplex.
5. Apply the threshold in the original material order. Repeat steps 3–5
   for exactly 500 updates per pixel. Print the four fractions in input order.

## Functions

```algodown
def parse_row(line: str, width: int) -> list[float]:
    fields = line.split(",")
    assert len(fields) == width, "unexpected band or material count"
    return [float(field) for field in fields]

def dot(u: list[float], v: list[float]) -> float:
    result = 0.0
    for band in range(60):
        result += u[band] * v[band]
    return result

def estimate(e0: list[float], e1: list[float], e2: list[float], e3: list[float]) -> None:
    g00 = dot(e0, e0)
    g01 = dot(e0, e1)
    g02 = dot(e0, e2)
    g03 = dot(e0, e3)
    g11 = dot(e1, e1)
    g12 = dot(e1, e2)
    g13 = dot(e1, e3)
    g22 = dot(e2, e2)
    g23 = dot(e2, e3)
    g33 = dot(e3, e3)
    step = 1.0 / (g00 + g11 + g22 + g33)
    count = 0
    for line in read_text("pixels.csv").split("\n"):
        if line == "":
            continue
        y = parse_row(line, 60)
        b0 = dot(e0, y)
        b1 = dot(e1, y)
        b2 = dot(e2, y)
        b3 = dot(e3, y)
        a0 = 0.25
        a1 = 0.25
        a2 = 0.25
        a3 = 0.25
        for iteration in range(500):
            z0 = a0 - step * (g00 * a0 + g01 * a1 + g02 * a2 + g03 * a3 - b0)
            z1 = a1 - step * (g01 * a0 + g11 * a1 + g12 * a2 + g13 * a3 - b1)
            z2 = a2 - step * (g02 * a0 + g12 * a1 + g22 * a2 + g23 * a3 - b2)
            z3 = a3 - step * (g03 * a0 + g13 * a1 + g23 * a2 + g33 * a3 - b3)
            # Sort the copy high to low with five compare-and-swap operations.
            p = z0
            q = z1
            r = z2
            s = z3
            if p < q:
                tmp = p
                p = q
                q = tmp
            if r < s:
                tmp = r
                r = s
                s = tmp
            if p < r:
                tmp = p
                p = r
                r = tmp
            if q < s:
                tmp = q
                q = s
                s = tmp
            if q < r:
                tmp = q
                q = r
                r = tmp
            threshold = (p + q + r + s - 1.0) / 4.0
            if s < threshold:
                threshold = (p + q + r - 1.0) / 3.0
                if r < threshold:
                    threshold = (p + q - 1.0) / 2.0
                    if q < threshold:
                        threshold = p - 1.0
            a0 = z0 - threshold
            a1 = z1 - threshold
            a2 = z2 - threshold
            a3 = z3 - threshold
            if a0 < 0.0:
                a0 = 0.0
            if a1 < 0.0:
                a1 = 0.0
            if a2 < 0.0:
                a2 = 0.0
            if a3 < 0.0:
                a3 = 0.0
        print(a0, a1, a2, a3)
        count += 1
    assert count == 2000, "expected 2000 pixels"
```

## Main

```algodown
e0: list[float] = []
e1: list[float] = []
e2: list[float] = []
e3: list[float] = []
for line in read_text("endmembers.csv").split("\n"):
    if line != "":
        row = parse_row(line, 4)
        e0.append(row[0])
        e1.append(row[1])
        e2.append(row[2])
        e3.append(row[3])
assert len(e0) == 60, "expected 60 bands"
estimate(e0, e1, e2, e3)
```
