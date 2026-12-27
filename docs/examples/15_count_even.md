---
project: count_even
algodown: 0.1
language: c
---

# Count even numbers

SPDX-License-Identifier: MIT

The numbered steps under Main count the even numbers from 1 through 6.

From the repository root on Linux or macOS, build the compiler and choose a
generator. The spec requests C. `--target bash` selects Bash for that build.

```sh
sh algodown/build.sh compiler algodown/build
sh algodown/build.sh generators algodown/build/packs c bash
algodown/build/algodown check docs/examples/15_count_even.md

algodown/build/algodown build docs/examples/15_count_even.md -o algodown/build/count-c
cc -std=c11 algodown/build/count-c/count_even.c algodown/build/count-c/mdc.c -lm -o algodown/build/count-c/count_even
algodown/build/count-c/count_even

algodown/build/algodown build docs/examples/15_count_even.md --target bash -o algodown/build/count-bash
bash algodown/build/count-bash/count_even.sh
```

## Main

1. Let *current* be 1.
2. Let *even_count* be 0.
3. While *current* ≤ 6:
   1. If *current* mod 2 = 0:
      1. Increase *even_count* by 1.
   2. Increase *current* by 1.
4. Print "Even numbers:", *even_count*.

## Output

```text
Even numbers: 3
```
