---
project: hello_world
---

# Hello, world

The front matter names the project. The numbered step under Main is the
program. The surrounding Markdown documents it.

With the standalone compiler and C generator installed, run these commands
from the repository root. [Build the standalone compiler](../../mdcode/README.md)

```sh
mdcode/build/mdcode check docs/examples/01_hello_world.md
mdcode/build/mdcode build docs/examples/01_hello_world.md --target c -o mdcode/build/hello
cc -std=c11 mdcode/build/hello/hello_world.c mdcode/build/hello/mdc.c -lm -o mdcode/build/hello/hello
mdcode/build/hello/hello
```

## Main

1. Print "Hello, world!".

## Output

```text
Hello, world!
```
