---
project: string_expressions
---

Methods and operators on strings and lists that an expression builds.

## Functions

```algodown
def f(n: int, a: str, b: bool) -> None:
    print(f"a{n}".upper(), (a + "q").upper(), f"{a}{n}"[0], f"{n}x" == "1x", len(f"{a}{n}z"))
    print(f"a{n}" * 2, f"{a}" + f"{n}", ("a" if b else "bb").upper(), (a * 2).replace("b", "c"))
    print(f" {a} ".strip() + "|", f"{a},{n}".split(","), "-".join([f"{a}{n}", a + "z"]))
    print(f"{a}{n}".startswith(a), f"{a}{n}".find("1"), f"{a}{n}" in "xab1y", "b" in f"{a}{n}")
    print((a + "q")[1:], f"{a}{n}"[-1], str(n + 1).upper(), not f"{a}{n}" == a)
    print(f"{f'{a}{n}'.upper()}!", (f"{a}{n}" if b else a).upper(), -(n + 1) * 2, (n + 1) * -2)
    print(f"{a}{n}" < f"{a}{n + 1}", int(f"{n}{n}") + 1, float(f"{n}.5") * 2.0)
    xs = [n, n + 1] + [n]
    print(([n] + [n + 1])[1], len([n] + xs), (xs + [9])[-1], (n + 1 if b else n) * 3)
```

## Main

```algodown
f(1, "ab", True)
```
