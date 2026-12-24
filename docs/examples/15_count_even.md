---
project: count_even
mdcode: 0.1
language: c
---

# Count even numbers

SPDX-License-Identifier: MIT

The numbered steps under Main count the even numbers from 1 through 6.

From the repository root on Linux or macOS, build the compiler and choose a
generator. The spec requests C. `--target bash` selects Bash for that build.

```sh
sh mdcode/build.sh compiler mdcode/build
sh mdcode/build.sh generators mdcode/build/packs c bash
mdcode/build/mdcode check docs/examples/15_count_even.md

mdcode/build/mdcode build docs/examples/15_count_even.md -o mdcode/build/count-c
cc -std=c11 mdcode/build/count-c/count_even.c mdcode/build/count-c/mdc.c -lm -o mdcode/build/count-c/count_even
mdcode/build/count-c/count_even

mdcode/build/mdcode build docs/examples/15_count_even.md --target bash -o mdcode/build/count-bash
bash mdcode/build/count-bash/count_even.sh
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
