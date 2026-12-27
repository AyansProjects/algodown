---
project: portable_values
profile: exact
---

# Portable reductions, comparisons and text

The labels use a supplementary character and fullwidth A. The final
display case uses a private-use character, U+E000, inside a collection.
Text sorts by code point, so capitals come first. `min` and `max` keep the
first of equal values, so the sign of zero follows the argument order, and
a value is replaced only by one that is strictly less (or greater), which
NaN never is.

## Main

```algodown
xs = [1e+16, 1.0, -1e+16]
total = 0.0
for x in xs:
    total += x
empty: list[float] = []
print(total, sum(xs), sum(xs) > 0.0, sum(empty))
i = 9007199254740993
f = 9007199254740992.0
print(i == f, i > f, i - 1 == f, i > 9007199254740992)
labels = ["😀", "Ａ"]
print(labels[0] < labels[1], labels[0] > labels[1], labels[0] <= labels[1], labels[0] >= labels[1])
print(sorted(labels), min(labels), max(labels))
print(min("😀", "Ａ"), max("😀", "Ａ"))
print(sorted(labels, key=lambda s: s, reverse=True))
print(min(labels, key=lambda s: s), max(labels, key=lambda s: s))
labels.sort()
print(labels, "x😀" > "xＡ", "😀" < "😀x", "😀" <= "😀")
hidden = "\ue000"
print([hidden], repr(hidden), str([hidden]))
print({"a": hidden}, ["\\ue000", "a\tb", "a'b"])
print(sorted(["b", "a", "B", "é", "Z"]), min("a", "B"), "a" < "B")
huge = float("1e308")
nan = huge * huge - huge * huge
print(min(-0.0, 0.0), max(-0.0, 0.0), min([0.0, -0.0]), sorted([0.0, -0.0, -1.0]))
print(min([1.0, nan]), max([nan, 1.0]), min(1.0, nan), max(nan, 1.0))
```

## Output

```text
0.0 0.0 False 0.0
True False True True
False True False True
['Ａ', '😀'] Ａ 😀
Ａ 😀
['😀', 'Ａ']
Ａ 😀
['Ａ', '😀'] True True True
[''] '' ['']
{'a': ''} ['\\ue000', 'a\tb', "a'b"]
['B', 'Z', 'a', 'b', 'é'] B False
-0.0 -0.0 0.0 [-1.0, 0.0, -0.0]
1.0 nan 1.0 nan
```
