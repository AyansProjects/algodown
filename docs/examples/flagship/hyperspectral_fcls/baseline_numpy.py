"""Independent vectorized reference for the four-material FCLS example. MIT."""
import sys

import numpy as np


def project(rows):
    """Project each row onto the unit simplex using sorted prefix sums."""
    descending = np.sort(rows, axis=1)[:, ::-1]
    sizes = np.arange(1, rows.shape[1] + 1)
    offsets = (np.cumsum(descending, axis=1) - 1.0) / sizes
    active = np.count_nonzero(descending > offsets, axis=1)
    threshold = offsets[np.arange(len(rows)), active - 1]
    return np.maximum(rows - threshold[:, None], 0.0)


def solve(spectra, pixels):
    step = 1.0 / np.sum(spectra * spectra)
    fractions = np.full((len(pixels), 4), 0.25)
    for _ in range(500):
        residuals = fractions @ spectra.T - pixels
        gradient = residuals @ spectra
        fractions = project(fractions - step * gradient)
    return fractions


if __name__ == "__main__":
    spectra = np.loadtxt("endmembers.csv", delimiter=",")
    pixels = np.loadtxt("pixels.csv", delimiter=",")
    np.savetxt(sys.stdout, solve(spectra, pixels), fmt="%.17g")
