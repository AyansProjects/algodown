# Security model

- **Algodown is not a sandbox.** Generated code runs with full host privileges: a program you run with
  `algodown run` or `algodown test` can do anything your account can do. Run only specs you trust or have read.
- **`## Native:` code is target-specific and breaks portability.** Algodown copies it into the program as
  written. It does not check what that code does. A linked native file must be inside the spec's folder: `build`
  refuses a symbolic link or junction that leads out of it.
- **Telemetry: `none`.** There are no update checks either.
- **Compiler network access during `check`, `build` and `test`: `none`.** The compiler and the packs contain
  no networking code. With networking switched off, `check`, `build`, `test` and `run`
  worked the same.

## What each command runs

| Command | Loads | Starts |
|---|---|---|
| `check`, `fmt` | nothing (`check --target` loads that pack) | nothing |
| `build` | the target's pack | nothing, except that `asm` calls your C compiler |
| `run`, `test` | the target's pack | the target's compiler or interpreter, then the generated program |
| `import` | nothing | nothing. The Python source is read, not run |

The tools that `run` and `test` start are yours, and Algodown does not control them. Some can use the network by
themselves: `dotnet` may restore packages, and the Scala command may download its parts. Your spec's own
`## Native:` code may too. To compile without starting any of them, use `build`.

A pack is a shared library that runs inside the compiler. Install packs only from people you trust, and point
`ALGODOWN_PACK_DIR` and `ALGODOWN_EXTERNAL_PACK_DIR` only at folders that others can't write to.

## List every native block and host call

Build the spec for the target you intend to run. This starts nothing. Then search the generated files:

```sh
algodown build SPEC --target python -o review
grep -rnEi ': Native: |read_?text|write_?text|file_?exists|read_?line|arguments *\(' review
```

On Windows:

```powershell
algodown build SPEC --target python -o review
Get-ChildItem review -Recurse -File | Select-String ': Native: |read_?text|write_?text|file_?exists|read_?line|arguments *\('
```

- `spec.md:12: Native: name` marks each native block or linked file, with its line in the spec. Read all of it.
- The other matches are the only host calls the language has: read or replace a text file, test whether a file
  exists, read a line of input, and read the program's arguments. The runtime's own definitions match as well.

Repeat this for each target you run, because each has its own native code. The result comes from the program
that would run, so a heading can't hide from it.

## Features outside this release

The compiler still accepts two features that this release does not support. A spec from someone else may use them.

- **Data documents** run through the Python pack. The `sqlite` and `pandas` engines read the local files that the
  document names. The `postgres` and `spark` engines connect to the server you configure.
- **Deployment files** are only written, never applied. Review a Dockerfile or a Kubernetes manifest before you
  use it: building an image downloads its base image.

Report security problems [privately](../SECURITY.md), not in a public issue.
