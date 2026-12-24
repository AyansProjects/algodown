"""Generate the original synthetic FCLS scene. MIT code, CC0-1.0 data."""
import argparse
from decimal import Context, Decimal as D, localcontext
import hashlib
import json
from pathlib import Path

SEED = 20261212
ROWS, COLS, BANDS = 50, 40, 60
MATERIALS = 4
SNR_DB = 30


def uniforms():
    """Deterministic open-interval variates without an external RNG state."""
    counter = 0
    while True:
        digest = hashlib.sha256(f"{SEED}:{counter}".encode("ascii")).digest()
        counter += 1
        for offset in range(0, 32, 8):
            k = int.from_bytes(digest[offset:offset + 8], "big")
            yield (D(k) + D("0.5")) / (1 << 64)


def normals(stream):
    """Marsaglia polar transform, two independent standard normals per pair."""
    while True:
        u, v = 2 * next(stream) - 1, 2 * next(stream) - 1
        radius = u*u + v*v
        if 0 < radius < 1:
            factor = (-2 * radius.ln() / radius).sqrt()
            yield u * factor
            yield v * factor


def reflectance(band, material):
    # Two broad synthetic peaks with different centres for each material.
    def peak(centre, width):
        return 1 / (1 + (D(band - centre) / width)**2)

    return (D("0.08") + D("0.61") * peak((6, 21, 37, 52)[material], 6)
            + D("0.17") * peak((35, 44, 13, 26)[material], 9))


def csv_bytes(rows):
    return "".join(",".join(format(x, ".18f") for x in row) + "\n"
                   for row in rows).encode("ascii")


def scene():
    stream = uniforms()
    spectra = [[reflectance(b, m) for m in range(MATERIALS)] for b in range(BANDS)]
    truth = []
    for _ in range(ROWS * COLS):
        # Independent Gamma(1,1) draws normalized to the simplex.
        weights = [-next(stream).ln() for _ in range(MATERIALS)]
        total = sum(weights)
        truth.append([w / total for w in weights])
    clean = [[sum(x*w for x, w in zip(row, fractions)) for row in spectra]
             for fractions in truth]
    gaussian = normals(stream)
    noise = [[next(gaussian) for _ in row] for row in clean]
    signal_energy = sum(x*x for row in clean for x in row)
    noise_energy = sum(n*n for row in noise for n in row)
    scale = (signal_energy / (noise_energy * D(10)**(SNR_DB / D(10)))).sqrt()
    measured = [[x + scale*n for x, n in zip(row, residual)]
                for row, residual in zip(clean, noise)]
    files = {"endmembers.csv": csv_bytes(spectra),
             "pixels.csv": csv_bytes(measured),
             "true_abundances.csv": csv_bytes(truth)}
    metadata = {
        "license": "CC0-1.0", "origin": "synthetic", "seed": SEED,
        "rows": ROWS, "columns": COLS, "bands": BANDS, "endmembers": MATERIALS,
        "pixels": ROWS * COLS, "order": "row-major", "header": False,
        "spectra": "Two synthetic Lorentzian peaks per material, zero-based bands",
        "uniforms": "SHA256(seed:counter), big-endian 64-bit midpoints",
        "dirichlet": [1.0] * MATERIALS,
        "noise": "Gaussian draws, one global rescaling by realized energy",
        "snr_db": SNR_DB, "snr_definition": "10 log10(sum(clean^2) / sum(noise^2))",
        "csv_sha256": {name: hashlib.sha256(data).hexdigest() for name, data in files.items()},
    }
    files["metadata.json"] = (json.dumps(metadata, indent=2, sort_keys=True) + "\n").encode()
    return files


def generate(directory):
    directory.mkdir(parents=True, exist_ok=False)
    with localcontext(Context(prec=40)):
        for name, data in scene().items():
            (directory / name).write_bytes(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="a new output directory")
    generate(parser.parse_args().directory)
