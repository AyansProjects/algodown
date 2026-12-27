---
project: backtracking
---

# Backtracking

Build a solution one choice at a time; as soon as a partial solution can't be completed, undo the last
choice and try the next. The search tree is huge in theory, but pruning keeps it small.

## Function: queens_safe

```algodown
def queens_safe(cols: list[int], col: int) -> bool:
    row = len(cols)
    for r in range(row):
        if cols[r] == col or abs(cols[r] - col) == row - r:
            return False
    return True
```

## Function: place_queens

Place one queen per row; `cols[r]` is the column of the queen in row `r`. Collects every solution.

```algodown
def place_queens(n: int, cols: Mut[list[int]], solutions: Mut[list[list[int]]]) -> None:
    if len(cols) == n:
        solutions.append(copy(cols))
        return
    for col in range(n):
        if queens_safe(cols, col):
            cols.append(col)
            place_queens(n, cols, solutions)
            cols.pop()
```

## Function: n_queens

```algodown
def n_queens(n: int) -> list[list[int]]:
    cols: list[int] = []
    solutions: list[list[int]] = []
    place_queens(n, cols, solutions)
    return solutions
```

## Function: board

```algodown
def board(cols: list[int]) -> list[str]:
    return ["".join(["Q" if c == col else "." for c in range(len(cols))]) for col in cols]
```

## Function: subset_sums

Every combination of the numbers that adds up to `target`, each number used at most once.

```algodown
def subset_sums(xs: list[int], target: int, start: int, chosen: Mut[list[int]], out: Mut[list[list[int]]]) -> None:
    if target == 0:
        out.append(copy(chosen))
        return
    for i in range(start, len(xs)):
        if xs[i] <= target:
            chosen.append(xs[i])
            subset_sums(xs, target - xs[i], i + 1, chosen, out)
            chosen.pop()
```

## Function: combinations

All ways to choose `k` of the numbers `1..n`, in order.

```algodown
def combinations(n: int, k: int, start: int, chosen: Mut[list[int]], out: Mut[list[list[int]]]) -> None:
    if len(chosen) == k:
        out.append(copy(chosen))
        return
    for x in range(start, n + 1):
        chosen.append(x)
        combinations(n, k, x + 1, chosen, out)
        chosen.pop()
```

## Function: parentheses

Every balanced string of `n` pairs of parentheses: add `(` while some are left, `)` while it would still
match.

```algodown
def parentheses(open_left: int, close_left: int, prefix: str, out: Mut[list[str]]) -> None:
    if open_left == 0 and close_left == 0:
        out.append(prefix)
        return
    if open_left > 0:
        parentheses(open_left - 1, close_left, prefix + "(", out)
    if close_left > open_left:
        parentheses(open_left, close_left - 1, prefix + ")", out)
```

## Function: sudoku_ok

```algodown
def sudoku_ok(g: list[list[int]], r: int, c: int, v: int) -> bool:
    for i in range(9):
        if g[r][i] == v or g[i][c] == v:
            return False
    br = r // 3 * 3
    bc = c // 3 * 3
    for i in range(br, br + 3):
        for j in range(bc, bc + 3):
            if g[i][j] == v:
                return False
    return True
```

## Function: solve_sudoku

Fill the first empty cell with each digit that fits, and recurse; undo on failure.

```algodown
def solve_sudoku(g: Mut[list[list[int]]]) -> bool:
    for r in range(9):
        for c in range(9):
            if g[r][c] == 0:
                for v in range(1, 10):
                    if sudoku_ok(g, r, c, v):
                        g[r][c] = v
                        if solve_sudoku(g):
                            return True
                        g[r][c] = 0
                return False
    return True
```

## Function: word_in_grid

Is the word spelled by a path of neighbouring cells, each used once? Mark a cell while it is on the path.

```algodown
def word_from(grid: Mut[list[list[str]]], word: str, k: int, r: int, c: int) -> bool:
    if k == len(word):
        return True
    if r < 0 or c < 0 or r >= len(grid) or c >= len(grid[0]) or grid[r][c] != word[k]:
        return False
    grid[r][c] = "#"
    found = False
    for dr, dc in [(1, 0), (-1, 0), (0, 1), (0, -1)]:
        if not found:
            found = word_from(grid, word, k + 1, r + dr, c + dc)
    grid[r][c] = word[k]
    return found

def word_in_grid(letters: list[str], word: str) -> bool:
    grid = [[ch for ch in row] for row in letters]
    for r in range(len(grid)):
        for c in range(len(grid[0])):
            if word_from(grid, word, 0, r, c):
                return True
    return False
```

## Main

```algodown
print("solutions to n queens for n = 1..8:", [len(n_queens(n)) for n in range(1, 9)])
first = n_queens(6)[0]
print("first 6-queens solution:", first)
for line in board(first):
    print("  " + line)
found: list[list[int]] = []
picked: list[int] = []
subset_sums([10, 1, 2, 7, 6, 5], 8, 0, picked, found)
print("subsets of [10, 1, 2, 7, 6, 5] adding to 8:", found)
chosen: list[int] = []
combos: list[list[int]] = []
combinations(5, 3, 1, chosen, combos)
print("choose 3 of 1..5:", len(combos), combos[:4], "...")
pairs: list[str] = []
parentheses(3, 3, "", pairs)
print("balanced with 3 pairs:", pairs)
puzzle = [
    [5, 3, 0, 0, 7, 0, 0, 0, 0],
    [6, 0, 0, 1, 9, 5, 0, 0, 0],
    [0, 9, 8, 0, 0, 0, 0, 6, 0],
    [8, 0, 0, 0, 6, 0, 0, 0, 3],
    [4, 0, 0, 8, 0, 3, 0, 0, 1],
    [7, 0, 0, 0, 2, 0, 0, 0, 6],
    [0, 6, 0, 0, 0, 0, 2, 8, 0],
    [0, 0, 0, 4, 1, 9, 0, 0, 5],
    [0, 0, 0, 0, 8, 0, 0, 7, 9],
]
solved = solve_sudoku(puzzle)
print("sudoku solved:", solved)
for row in puzzle:
    print("  " + " ".join([str(v) for v in row]))
letters = ["ABCE", "SFCS", "ADEE"]
print("words in the grid:", [w for w in ["ABCCED", "SEE", "ABCB", "FCSE"] if word_in_grid(letters, w)])
```

## Output

Expected output

```text
solutions to n queens for n = 1..8: [1, 0, 0, 2, 10, 4, 40, 92]
first 6-queens solution: [1, 3, 5, 0, 2, 4]
  .Q....
  ...Q..
  .....Q
  Q.....
  ..Q...
  ....Q.
subsets of [10, 1, 2, 7, 6, 5] adding to 8: [[1, 2, 5], [1, 7], [2, 6]]
choose 3 of 1..5: 10 [[1, 2, 3], [1, 2, 4], [1, 2, 5], [1, 3, 4]] ...
balanced with 3 pairs: ['((()))', '(()())', '(())()', '()(())', '()()()']
sudoku solved: True
  5 3 4 6 7 8 9 1 2
  6 7 2 1 9 5 3 4 8
  1 9 8 3 4 2 5 6 7
  8 5 9 7 6 1 4 2 3
  4 2 6 8 5 3 7 9 1
  7 1 3 9 2 4 8 5 6
  9 6 1 5 3 7 2 8 4
  2 8 7 4 1 9 6 3 5
  3 4 5 2 8 6 1 7 9
words in the grid: ['ABCCED', 'SEE', 'FCSE']
```
