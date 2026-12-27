"""Generate small delivery tables and independent answers using only Python's standard library.

Run from the repository root with python3 algodown/tests/tensors/shapes.py.
Then run algodown/build/algodown test algodown/build/tensors/small.md --target c python javascript.
"""

from itertools import product
from pathlib import Path


def table(rows, columns):
    if not rows or not columns:
        return f"zero matrix({rows}, {columns})", [[0.0] * columns for _ in range(rows)]
    values = [[float((r * 3 + c * 7 + columns) % 11 - 5)
               for c in range(columns)] for r in range(rows)]
    return f"the matrix {values}", values


def orders(shops, kinds, items):
    boxes, counts = table(shops, kinds)
    contents, amounts = table(kinds, items)
    # Distribute one kind of box at a time across all shops. Small integer
    # entries keep each intermediate result exactly representable.
    out = [[0.0] * items for _ in range(shops)]
    for kind, quantities in enumerate(amounts):
        for shop, row in enumerate(counts):
            for item, amount in enumerate(quantities):
                out[shop][item] += amount * row[kind]
    by_item = [sum((row[j] for row in out), 0.0) for j in range(items)]
    by_shop = [sum(row, 0.0) for row in out]
    return boxes, contents, [out, by_item, by_shop]


def write_cases(path):
    steps, answers = [], []
    for i, shape in enumerate(product(range(4), repeat=3)):
        boxes, contents, expected = orders(*shape)
        steps.extend([
            f"Let *boxes{i}* be {boxes}",
            f"Let *items{i}* be {contents}",
            f"Let *order{i}* be the matrix product of *boxes{i}* and *items{i}*",
            f"Print *order{i}*",
            f"Print the sum of *order{i}* over rows",
            f"Print the sum of *order{i}* over columns",
        ])
        answers.extend(expected)
    header = "---\nproject: small_orders\n---\n\n# Small delivery tables\n\n## Main\n\n"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(header + "".join(f"{i}. {step}.\n" for i, step in enumerate(steps, 1)), encoding="utf-8")
    path.with_suffix(".txt").write_bytes("".join(f"{value}\n" for value in answers).encode("utf-8"))


if __name__ == "__main__":
    write_cases(Path(__file__).resolve().parents[2] / "build" / "tensors" / "small.md")
