---
project: greedy_algorithms
---

# Greedy algorithms

Make the choice that looks best right now and never reconsider. That is only correct for problems with the
right structure, so each function here says why it works (or when it doesn't).

## Record: Interval

| field | type |
|-------|------|
| start | int  |
| end   | int  |

## Record: Item

| field  | type  |
|--------|-------|
| name   | str   |
| weight | float |
| value  | float |

## Function: activity_selection

The most meetings one room can host: always take the meeting that ends first. Finishing early leaves the
most room for the rest.

```algodown
def activity_selection(meetings: list[Interval]) -> list[Interval]:
    chosen: list[Interval] = []
    free_from = -1
    for m in sorted(meetings, key=lambda m: m.end):
        if m.start >= free_from:
            chosen.append(m)
            free_from = m.end
    return chosen
```

## Function: merge_intervals

Sort by start; each interval either overlaps the last merged one (extend it) or starts a new one.

```algodown
def merge_intervals(intervals: list[Interval]) -> list[Interval]:
    out: list[Interval] = []
    for iv in sorted(intervals, key=lambda iv: iv.start):
        if len(out) > 0 and iv.start <= out[-1].end:
            last = out.pop()
            out.append(Interval(last.start, max(last.end, iv.end)))
        else:
            out.append(iv)
    return out
```

## Function: fractional_knapsack

When items can be cut (flour, not laptops), take the best value per kilo first. (For whole items greedy
fails; see the dynamic programming knapsack.)

```algodown
def fractional_knapsack(items: list[Item], capacity: float) -> float:
    total = 0.0
    room = capacity
    for it in sorted(items, key=lambda it: it.value / it.weight, reverse=True):
        if room <= 0:
            break
        take = min(it.weight, room)
        total += take * it.value / it.weight
        room -= take
    return total
```

## Function: greedy_coins

Largest coin first. Correct for euro and dollar coins, but not for every coin system: with coins 1, 3 and 4,
greedy pays 6 as 4 + 1 + 1, while 3 + 3 is shorter.

```algodown
def greedy_coins(coins: list[int], amount: int) -> list[int]:
    out: list[int] = []
    left = amount
    for c in sorted(coins, reverse=True):
        while left >= c:
            out.append(c)
            left -= c
    return out
```

## Function: can_jump

Each number is the longest jump from that position; can you reach the end? Track the farthest reachable
index.

```algodown
def can_jump(jumps: list[int]) -> bool:
    farthest = 0
    for i in range(len(jumps)):
        if i > farthest:
            return False
        farthest = max(farthest, i + jumps[i])
    return True
```

## Function: min_platforms

Trains arrive and depart; how many platforms does the station need? Sweep the sorted times, counting trains
present.

```algodown
def min_platforms(arrivals: list[int], departures: list[int]) -> int:
    a = sorted(arrivals)
    d = sorted(departures)
    i = 0
    j = 0
    present = 0
    most = 0
    while i < len(a):
        if a[i] <= d[j]:
            present += 1
            most = max(most, present)
            i += 1
        else:
            present -= 1
            j += 1
    return most
```

## Function: assign_cookies

Each child needs a cookie of at least their greed; give the smallest cookie that satisfies the least greedy
child first.

```algodown
def assign_cookies(greed: list[int], cookies: list[int]) -> int:
    g = sorted(greed)
    c = sorted(cookies)
    child = 0
    for size in c:
        if child < len(g) and size >= g[child]:
            child += 1
    return child
```

## Main

```algodown
meetings = [Interval(1, 4), Interval(3, 5), Interval(0, 6), Interval(5, 7), Interval(3, 9), Interval(5, 9),
            Interval(6, 10), Interval(8, 11), Interval(8, 12), Interval(2, 14), Interval(12, 16)]
print("meetings:", [(m.start, m.end) for m in activity_selection(meetings)])
merged = merge_intervals([Interval(1, 3), Interval(8, 10), Interval(2, 6), Interval(15, 18), Interval(17, 20)])
print("merged:", [(m.start, m.end) for m in merged])
pantry = [Item("flour", 10.0, 60.0), Item("sugar", 20.0, 100.0), Item("rice", 30.0, 120.0)]
print("fractional knapsack, 50 kg:", fractional_knapsack(pantry, 50.0))
print("greedy change for 289:", greedy_coins([1, 2, 5, 10, 20, 50, 100, 200], 289))
print("greedy change for 6 with [1, 3, 4]:", greedy_coins([1, 3, 4], 6), "(not optimal)")
print("can jump [2, 3, 1, 1, 4]?", can_jump([2, 3, 1, 1, 4]), " [3, 2, 1, 0, 4]?", can_jump([3, 2, 1, 0, 4]))
print("platforms:", min_platforms([900, 940, 950, 1100, 1500, 1800], [910, 1200, 1120, 1130, 1900, 2000]))
print("happy children:", assign_cookies([1, 2, 3], [1, 1]), assign_cookies([1, 2], [1, 2, 3]))
```

## Output

Expected output

```text
meetings: [(1, 4), (5, 7), (8, 11), (12, 16)]
merged: [(1, 6), (8, 10), (15, 20)]
fractional knapsack, 50 kg: 240.0
greedy change for 289: [200, 50, 20, 10, 5, 2, 2]
greedy change for 6 with [1, 3, 4]: [4, 1, 1] (not optimal)
can jump [2, 3, 1, 1, 4]? True  [3, 2, 1, 0, 4]? False
platforms: 3
happy children: 1 2
```
