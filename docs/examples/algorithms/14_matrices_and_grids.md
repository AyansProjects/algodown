---
project: matrices_and_grids
---

# Matrices and grids

A matrix is a list of rows, each a list of numbers: `m[r][c]` is row `r`, column `c`. Grids of cells (maps,
mazes, images) are the same shape and use the same loops, plus searches that move between neighbouring cells.

## Function: transpose

```algodown
def transpose(m: list[list[int]]) -> list[list[int]]:
    return [[m[r][c] for r in range(len(m))] for c in range(len(m[0]))]
```

## Function: multiply

Row times column: `(n×k)·(k×m)` gives `n×m`, `O(n·k·m)`.

```algodown
def multiply(a: list[list[int]], b: list[list[int]]) -> list[list[int]]:
    out = [[0 for _ in range(len(b[0]))] for _ in range(len(a))]
    for i in range(len(a)):
        for j in range(len(b[0])):
            for k in range(len(b)):
                out[i][j] += a[i][k] * b[k][j]
    return out
```

## Function: rotate

Rotate a square matrix a quarter turn clockwise: the transpose with each row reversed.

```algodown
def rotate(m: list[list[int]]) -> list[list[int]]:
    out = transpose(m)
    for i in range(len(out)):
        out[i].reverse()
    return out
```

## Function: spiral

Read the matrix in a clockwise spiral by shrinking four borders.

```algodown
def spiral(m: list[list[int]]) -> list[int]:
    out: list[int] = []
    top = 0
    bottom = len(m) - 1
    left = 0
    right = len(m[0]) - 1
    while top <= bottom and left <= right:
        for c in range(left, right + 1):
            out.append(m[top][c])
        for r in range(top + 1, bottom + 1):
            out.append(m[r][right])
        if top < bottom:
            for c in range(right - 1, left - 1, -1):
                out.append(m[bottom][c])
        if left < right:
            for r in range(bottom - 1, top, -1):
                out.append(m[r][left])
        top += 1
        bottom -= 1
        left += 1
        right -= 1
    return out
```

## Function: determinant

By expansion along the first row (Laplace): fine for small matrices, `O(n!)` in general.

```algodown
def determinant(m: list[list[int]]) -> int:
    n = len(m)
    if n == 1:
        return m[0][0]
    total = 0
    for col in range(n):
        minor = [[m[r][c] for c in range(n) if c != col] for r in range(1, n)]
        sign = 1 if col % 2 == 0 else -1
        total += sign * m[0][col] * determinant(minor)
    return total
```

## Function: pascal

Pascal's triangle: each number is the sum of the two above it.

```algodown
def pascal(rows: int) -> list[list[int]]:
    out: list[list[int]] = []
    row = [1]
    for _ in range(rows):
        out.append(copy(row))
        nxt = [1]
        for i in range(len(row) - 1):
            nxt.append(row[i] + row[i + 1])
        nxt.append(1)
        row = copy(nxt)
    return out
```

## Function: sink_island

Flood fill: turn a land cell and every land cell connected to it into water.

```algodown
def sink_island(grid: Mut[list[list[str]]], r: int, c: int) -> None:
    if r < 0 or c < 0 or r >= len(grid) or c >= len(grid[0]) or grid[r][c] != "#":
        return
    grid[r][c] = "."
    sink_island(grid, r + 1, c)
    sink_island(grid, r - 1, c)
    sink_island(grid, r, c + 1)
    sink_island(grid, r, c - 1)
```

## Function: count_islands

Every land cell not yet sunk starts a new island.

```algodown
def count_islands(rows: list[str]) -> int:
    grid = [[ch for ch in row] for row in rows]
    islands = 0
    for r in range(len(grid)):
        for c in range(len(grid[0])):
            if grid[r][c] == "#":
                islands += 1
                sink_island(grid, r, c)
    return islands
```

## Function: maze_distance

The fewest steps from `S` to `E` through open cells: breadth-first search over the grid, with cells numbered
`r * width + c`.

```algodown
def maze_distance(rows: list[str]) -> int:
    height = len(rows)
    width = len(rows[0])
    start = 0
    for r in range(height):
        for c in range(width):
            if rows[r][c] == "S":
                start = r * width + c
    dist = {start: 0}
    queue = [start]
    while len(queue) > 0:
        cell = queue.pop(0)
        r = cell // width
        c = cell % width
        if rows[r][c] == "E":
            return dist[cell]
        for dr, dc in [(1, 0), (-1, 0), (0, 1), (0, -1)]:
            nr = r + dr
            nc = c + dc
            if 0 <= nr < height and 0 <= nc < width and rows[nr][nc] != "#" and nr * width + nc not in dist:
                dist[nr * width + nc] = dist[cell] + 1
                queue.append(nr * width + nc)
    return -1
```

## Function: game_of_life

One generation of Conway's Game of Life: a live cell survives with 2 or 3 live neighbours, a dead cell comes
alive with exactly 3.

```algodown
def game_of_life(rows: list[str]) -> list[str]:
    out: list[str] = []
    for r in range(len(rows)):
        line = ""
        for c in range(len(rows[0])):
            alive = 0
            for dr in [-1, 0, 1]:
                for dc in [-1, 0, 1]:
                    nr = r + dr
                    nc = c + dc
                    if (dr != 0 or dc != 0) and 0 <= nr < len(rows) and 0 <= nc < len(rows[0]):
                        if rows[nr][nc] == "O":
                            alive += 1
            if alive == 3 or (alive == 2 and rows[r][c] == "O"):
                line += "O"
            else:
                line += "."
        out.append(line)
    return out
```

## Main

```algodown
m = [[1, 2, 3], [4, 5, 6]]
print("transpose:", transpose(m))
print("product:", multiply(m, [[7, 8], [9, 10], [11, 12]]))
square = [[1, 2, 3], [4, 5, 6], [7, 8, 9]]
print("rotated:", rotate(square))
print("spiral:", spiral([[1, 2, 3, 4], [5, 6, 7, 8], [9, 10, 11, 12]]))
print("determinant:", determinant([[2, -3, 1], [2, 0, -1], [1, 4, 5]]))
for row in pascal(6):
    print("  " + " ".join([str(v) for v in row]))
world = ["##..#", "#...#", "..#..", ".....", "##.##"]
print("islands:", count_islands(world))
maze = ["S.#.....", ".##.###.", "....#...", "##.##.#.", "...#..#E"]
print("steps through the maze:", maze_distance(maze))
glider = [".O...", "..O..", "OOO..", ".....", "....."]
for _ in range(4):
    glider = game_of_life(glider)
print("glider after 4 generations:")
for line in glider:
    print("  " + line)
```

## Output

Expected output

```text
transpose: [[1, 4], [2, 5], [3, 6]]
product: [[58, 64], [139, 154]]
rotated: [[7, 4, 1], [8, 5, 2], [9, 6, 3]]
spiral: [1, 2, 3, 4, 8, 12, 11, 10, 9, 5, 6, 7]
determinant: 49
  1
  1 1
  1 2 1
  1 3 3 1
  1 4 6 4 1
  1 5 10 10 5 1
islands: 5
steps through the maze: 15
glider after 4 generations:
  .....
  ..O..
  ...O.
  .OOO.
  .....
```
