---
project: hello_world
---

# Hello, world

The front matter names the project. The numbered step under Main is the
program. The surrounding Markdown documents it.

With the standalone compiler and C generator installed, run these commands
from the repository root. [Build the standalone compiler](../../algodown/README.md)

```sh
algodown/build/algodown check docs/examples/01_hello_world.md
algodown/build/algodown build docs/examples/01_hello_world.md --target c -o algodown/build/hello
cc -std=c11 algodown/build/hello/hello_world.c algodown/build/hello/mdc.c -lm -o algodown/build/hello/hello
algodown/build/hello/hello
```

## Main

1. Print "Hello, world!".

## Output

```text
Hello, world!
```
