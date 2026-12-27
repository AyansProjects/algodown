---
project: python_versions
---

## Enum: Mode

- FAST
- SLOW

## Class: Box[T]

| field | type |
|---|---|
| v | T |

```algodown
def get(self) -> T:
    return self.v
```

## Class: OptBox extends Box[int | None]

```algodown
def empty(self) -> bool:
    return self.v is None
```

## Class: Deep extends Box[dict[str, list[tuple[int, bool | None]]]]

## Class: Pair[A, B] extends Box[A]

| field | type |
|---|---|
| w | B |

## Record: Same[T]

| field | type |
|---|---|
| a | T |

## Class: K

| field | type |
|---|---|
| a | int |

## Class: Named[K]

| field | type |
|---|---|
| v | K |

## Functions

```algodown
def pick(k: int) -> Mode:
    print("picked")
    return Mode.SLOW if k > 0 else Mode.FAST
```

## Main

```algodown
print(Same(1) == Same(1), Same("q"), Box(3).get())
d = {"a": 1, "#": 2}
xs = ["p", "q"]
print(f"{{#}} {d["#"]} {d["a"]} {"\n".join(xs)} {"it's"}")
match pick(1):
    case Mode.FAST:
        print("fast")
    case Mode.SLOW:
        match pick(0):
            case Mode.FAST:
                print("inner fast")
            case _:
                print("other")
print(Named(3).v, K(4).a)
match pick(1):
    case Mode.FAST | Mode.SLOW:
        print("both")
match pick(1):
    case _:
        print("always")
```
