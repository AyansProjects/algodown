---
project: text
---

## Host Functions

```algodown
def announce(label: str) -> None:
    print(label)

def maybe_word(give_word: bool) -> str | None:
    if give_word:
        return "word"
    return
```

## Main

```algodown
word = "hé🙂"
word += "!"
print(word, len(word))
print("ab" * 3)
print("[" + "x" * -2 + "]")
print(-2 ** 2, (-2) ** 2, 2 ** 3 ** 2, 0 ** 0)
print("é" == "é", "é" != "é", ("e" + "́") == "é", "é!" != "é" + "!")
announce("called")
print(announce("again") is None, maybe_word(False) is None, maybe_word(True))
```
