---
project: dynamic_programming
---

# Dynamic programming

When a problem's answer is built from the answers to smaller, overlapping problems, solve each small problem
once and keep the result: either top-down (recursion plus a memo) or bottom-up (fill a table).

## Function: fib_memo

Top-down: naive recursive Fibonacci makes an exponential number of calls; with a memo, each `n` is
computed once.

```algodown
def fib_memo(n: int, memo: Mut[dict[int, int]]) -> int:
    if n <= 1:
        return n
    if n in memo:
        return memo[n]
    a = fib_memo(n - 1, memo)
    b = fib_memo(n - 2, memo)
    memo[n] = a + b
    return a + b
```

## Function: climb_stairs

Ways to climb `n` steps taking 1 or 2 at a time: `ways(n) = ways(n-1) + ways(n-2)`.

```algodown
def climb_stairs(n: int) -> int:
    ways = [1, 1]
    for i in range(2, n + 1):
        nxt = ways[i - 1] + ways[i - 2]
        ways.append(nxt)
    return ways[n]
```

## Function: min_coins

The fewest coins that make `amount` (-1 if impossible). `best[a]` is the answer for amount `a`.

```algodown
def min_coins(coins: list[int], amount: int) -> int:
    impossible = amount + 1
    best = [0] + [impossible for _ in range(amount)]
    for a in range(1, amount + 1):
        for c in coins:
            if c <= a and best[a - c] + 1 < best[a]:
                best[a] = best[a - c] + 1
    return -1 if best[amount] == impossible else best[amount]
```

## Function: count_change

How many different ways to make `amount` (order doesn't matter): loop over coins outside, amounts inside.

```algodown
def count_change(coins: list[int], amount: int) -> int:
    ways = [1] + [0 for _ in range(amount)]
    for c in coins:
        for a in range(c, amount + 1):
            ways[a] += ways[a - c]
    return ways[amount]
```

## Function: lcs

The longest common subsequence of two strings, with the table walked back to recover the letters.

```algodown
def lcs(a: str, b: str) -> str:
    n = len(a)
    m = len(b)
    t = [[0 for _ in range(m + 1)] for _ in range(n + 1)]
    for i in range(1, n + 1):
        for j in range(1, m + 1):
            if a[i - 1] == b[j - 1]:
                t[i][j] = t[i - 1][j - 1] + 1
            else:
                t[i][j] = max(t[i - 1][j], t[i][j - 1])
    out = ""
    i = n
    j = m
    while i > 0 and j > 0:
        if a[i - 1] == b[j - 1]:
            out = a[i - 1] + out
            i -= 1
            j -= 1
        elif t[i - 1][j] >= t[i][j - 1]:
            i -= 1
        else:
            j -= 1
    return out
```

## Function: edit_distance

Levenshtein distance: the fewest insertions, deletions and substitutions turning one word into another.
Spell checkers use it.

```algodown
def edit_distance(a: str, b: str) -> int:
    prev = [j for j in range(len(b) + 1)]
    for i in range(1, len(a) + 1):
        cur = [i]
        for j in range(1, len(b) + 1):
            cost = 0 if a[i - 1] == b[j - 1] else 1
            best = min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost)
            cur.append(best)
        prev = copy(cur)
    return prev[len(b)]
```

## Function: knapsack

0/1 knapsack: the most value that fits in a bag of `capacity`, each item taken at most once. Going through
capacities downwards makes sure an item isn't used twice.

```algodown
def knapsack(weights: list[int], values: list[int], capacity: int) -> int:
    best = [0 for _ in range(capacity + 1)]
    for k in range(len(weights)):
        for c in range(capacity, weights[k] - 1, -1):
            best[c] = max(best[c], best[c - weights[k]] + values[k])
    return best[capacity]
```

## Function: longest_increasing

The length of the longest strictly increasing subsequence, `O(n²)`.

```algodown
def longest_increasing(xs: list[int]) -> int:
    if len(xs) == 0:
        return 0
    ending = [1 for _ in xs]
    for i in range(len(xs)):
        for j in range(i):
            if xs[j] < xs[i] and ending[j] + 1 > ending[i]:
                ending[i] = ending[j] + 1
    return max(ending)
```

## Function: max_subarray

Kadane's algorithm: the largest sum of a contiguous run. Either extend the best run ending at the previous
item, or start again here. `O(n)`.

```algodown
def max_subarray(xs: list[int]) -> int:
    best = xs[0]
    current = xs[0]
    for x in xs[1:]:
        current = max(x, current + x)
        best = max(best, current)
    return best
```

## Function: grid_paths

Paths from the top-left to the bottom-right of a grid moving only right or down, avoiding blocked cells (1).

```algodown
def grid_paths(grid: list[list[int]]) -> int:
    rows = len(grid)
    cols = len(grid[0])
    paths = [[0 for _ in range(cols)] for _ in range(rows)]
    for r in range(rows):
        for c in range(cols):
            if grid[r][c] == 1:
                paths[r][c] = 0
            elif r == 0 and c == 0:
                paths[r][c] = 1
            else:
                from_above = paths[r - 1][c] if r > 0 else 0
                from_left = paths[r][c - 1] if c > 0 else 0
                paths[r][c] = from_above + from_left
    return paths[rows - 1][cols - 1]
```

## Main

```algodown
memo: dict[int, int] = {}
f80 = fib_memo(80, memo)
print("fib(80) with a memo:", f80, "using", len(memo), "stored answers")
print("ways to climb 1..10 stairs:", [climb_stairs(n) for n in range(1, 11)])
print("fewest coins for 63 with [1, 5, 10, 21, 25]:", min_coins([1, 5, 10, 21, 25], 63))
print("fewest coins for 7 with [2, 4]:", min_coins([2, 4], 7))
print("ways to change 100 with [1, 5, 10, 25, 50]:", count_change([1, 5, 10, 25, 50], 100))
print("LCS of 'AGGTAB' and 'GXTXAYB':", lcs("AGGTAB", "GXTXAYB"))
print("edit distance kitten -> sitting:", edit_distance("kitten", "sitting"))
print("edit distance sunday -> saturday:", edit_distance("sunday", "saturday"))
print("knapsack:", knapsack([1, 3, 4, 5], [1, 4, 5, 7], 7))
print("longest increasing in [10, 9, 2, 5, 3, 7, 101, 18]:", longest_increasing([10, 9, 2, 5, 3, 7, 101, 18]))
print("max subarray of [-2, 1, -3, 4, -1, 2, 1, -5, 4]:", max_subarray([-2, 1, -3, 4, -1, 2, 1, -5, 4]))
print("grid paths:", grid_paths([[0, 0, 0], [0, 1, 0], [0, 0, 0]]))
```

## Output

Expected output

```text
fib(80) with a memo: 23416728348467685 using 79 stored answers
ways to climb 1..10 stairs: [1, 2, 3, 5, 8, 13, 21, 34, 55, 89]
fewest coins for 63 with [1, 5, 10, 21, 25]: 3
fewest coins for 7 with [2, 4]: -1
ways to change 100 with [1, 5, 10, 25, 50]: 292
LCS of 'AGGTAB' and 'GXTXAYB': GTAB
edit distance kitten -> sitting: 3
edit distance sunday -> saturday: 3
knapsack: 9
longest increasing in [10, 9, 2, 5, 3, 7, 101, 18]: 4
max subarray of [-2, 1, -3, 4, -1, 2, 1, -5, 4]: 6
grid paths: 2
```
