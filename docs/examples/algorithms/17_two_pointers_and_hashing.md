---
project: two_pointers_and_hashing
---

# Two pointers, sliding windows and hashing

Three techniques that turn many `O(n²)` "check every pair" problems into `O(n)`: remember what you've seen
in a dict or set, walk two indexes towards each other through a sorted list, or slide a window along it.

## Function: two_sum

Indexes of two numbers adding up to `target`: for each number, have we already seen its partner?

```algodown
def two_sum(xs: list[int], target: int) -> tuple[int, int]:
    seen: dict[int, int] = {}
    for i in range(len(xs)):
        partner = target - xs[i]
        if partner in seen:
            return (seen[partner], i)
        seen[xs[i]] = i
    return (-1, -1)
```

## Function: pair_with_sum

The same question on a sorted list, with no extra memory: move whichever end makes the sum closer.

```algodown
def pair_with_sum(sorted_xs: list[int], target: int) -> tuple[int, int]:
    lo = 0
    hi = len(sorted_xs) - 1
    while lo < hi:
        total = sorted_xs[lo] + sorted_xs[hi]
        if total == target:
            return (sorted_xs[lo], sorted_xs[hi])
        if total < target:
            lo += 1
        else:
            hi -= 1
    return (0, 0)
```

## Function: dedupe_sorted

Remove duplicates from a sorted list in place; returns how many distinct values are now at the front.

```algodown
def dedupe_sorted(xs: Mut[list[int]]) -> int:
    if len(xs) == 0:
        return 0
    write = 1
    for read in range(1, len(xs)):
        if xs[read] != xs[write - 1]:
            xs[write] = xs[read]
            write += 1
    return write
```

## Function: max_window_sum

The largest sum of `k` neighbouring numbers: slide the window, adding the new item and dropping the old.

```algodown
def max_window_sum(xs: list[int], k: int) -> int:
    window = sum(xs[:k])
    best = window
    for i in range(k, len(xs)):
        window += xs[i] - xs[i - k]
        best = max(best, window)
    return best
```

## Function: longest_unique

The longest stretch of a string with no repeated character: grow the window on the right, shrink it from the
left when a character repeats.

```algodown
def longest_unique(s: str) -> str:
    last_seen: dict[str, int] = {}
    start = 0
    best_start = 0
    best_len = 0
    for i in range(len(s)):
        ch = s[i]
        if ch in last_seen and last_seen[ch] >= start:
            start = last_seen[ch] + 1
        last_seen[ch] = i
        if i - start + 1 > best_len:
            best_len = i - start + 1
            best_start = start
    return s[best_start:best_start + best_len]
```

## Function: most_water

Two walls and the ground hold water; which pair holds the most? Move the shorter wall inwards: the taller one
can't do better with a narrower gap.

```algodown
def most_water(heights: list[int]) -> int:
    lo = 0
    hi = len(heights) - 1
    best = 0
    while lo < hi:
        best = max(best, min(heights[lo], heights[hi]) * (hi - lo))
        if heights[lo] < heights[hi]:
            lo += 1
        else:
            hi -= 1
    return best
```

## Function: dutch_flag

Sort a list of 0s, 1s and 2s in one pass with three pointers (Dijkstra's Dutch national flag problem).

```algodown
def dutch_flag(xs: Mut[list[int]]) -> None:
    lo = 0
    mid = 0
    hi = len(xs) - 1
    while mid <= hi:
        if xs[mid] == 0:
            tmp = xs[lo]
            xs[lo] = xs[mid]
            xs[mid] = tmp
            lo += 1
            mid += 1
        elif xs[mid] == 1:
            mid += 1
        else:
            tmp2 = xs[hi]
            xs[hi] = xs[mid]
            xs[mid] = tmp2
            hi -= 1
```

## Function: first_unique

The first character that occurs only once: count, then scan again.

```algodown
def first_unique(s: str) -> str:
    counts: dict[str, int] = {}
    for ch in s:
        counts[ch] = counts.get(ch, 0) + 1
    for ch in s:
        if counts[ch] == 1:
            return ch
    return ""
```

## Function: group_anagrams

Words with the same letters share a key: their letters sorted.

```algodown
def group_anagrams(words: list[str]) -> list[list[str]]:
    groups: dict[str, list[str]] = {}
    for w in words:
        key = "".join(sorted([ch for ch in w]))
        if key not in groups:
            groups[key] = []
        groups[key].append(w)
    return [g for g in groups.values()]
```

## Function: has_duplicate_within

Does any value repeat within `k` positions? A set holds the last `k` values.

```algodown
def has_duplicate_within(xs: list[int], k: int) -> bool:
    window: set[int] = set()
    for i in range(len(xs)):
        if xs[i] in window:
            return True
        window.add(xs[i])
        if len(window) > k:
            window.remove(xs[i - k])
    return False
```

## Main

```algodown
print("two sum to 9 in [2, 7, 11, 15]:", two_sum([2, 7, 11, 15], 9))
print("pair adding to 16 in a sorted list:", pair_with_sum([1, 3, 4, 6, 8, 10, 13], 16))
xs = [1, 1, 2, 3, 3, 3, 4, 5, 5]
n = dedupe_sorted(xs)
print("distinct:", xs[:n])
print("best 3-day sum:", max_window_sum([2, 1, 5, 1, 3, 2, 9, 1], 3))
print("longest without repeats:", longest_unique("abcabcbb"), longest_unique("pwwkew"))
print("most water:", most_water([1, 8, 6, 2, 5, 4, 8, 3, 7]))
flags = [2, 0, 2, 1, 1, 0, 1, 2, 0]
dutch_flag(flags)
print("dutch flag:", flags)
print("first unique letter:", first_unique("swiss"), first_unique("level"))
print("anagram groups:", group_anagrams(["eat", "tea", "tan", "ate", "nat", "bat"]))
print("repeat within 3:", has_duplicate_within([1, 2, 3, 1], 3), has_duplicate_within([1, 2, 3, 4, 1], 3))
```

## Output

Expected output

```text
two sum to 9 in [2, 7, 11, 15]: (0, 1)
pair adding to 16 in a sorted list: (3, 13)
distinct: [1, 2, 3, 4, 5]
best 3-day sum: 14
longest without repeats: abc wke
most water: 49
dutch flag: [0, 0, 0, 1, 1, 1, 2, 2, 2]
first unique letter: w v
anagram groups: [['eat', 'tea', 'ate'], ['tan', 'nat'], ['bat']]
repeat within 3: True False
```
