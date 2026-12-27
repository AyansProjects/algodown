# Fork or vendor Algodown

You never need this project to keep going in order to keep your programs.

- **Generated code is yours.** User programs and the code generated from them belong to the user. The runtime
  files copied beside them, such as `mdc.h` or `mdc.py`, are under the [MIT licence](../LICENSE): keep their notice.
- **The generated code does not need Algodown.** Commit it, build it with the target's own tools and edit it.
- **The compiler is plain C11** without third-party libraries. It builds offline.

## Build from a copy

You need a C11 compiler and a shell. From the repository root:

```sh
sh algodown/build.sh compiler algodown/build
sh algodown/build.sh generators algodown/build/packs $(sh algodown/build.sh targets)
sh algodown/tests/conformance.sh --emit-to algodown/build/emitted
sh algodown/tests/conformance.sh --run-from algodown/build/emitted c
```

The third command generates every fixture for every target, and the fourth compiles and compares the C programs.
On Windows, use `algodown\build.ps1` as in the [Windows guide](../algodown/README.md#windows).

## Check that your copy generates the same code

The [flagship programs](examples/flagship/generated/) are committed. Generate them again and compare:

```sh
sh algodown/tests/regenerate.sh
```

This writes nothing in the repository. It passes only if every generated file is byte for byte the same, twice.

## Vendor only what you use

Keep the `algodown` executable, `packs/algodown-<target>.so` for your targets, `LICENSE` and
`THIRD_PARTY_NOTICES.md`. Pin a release: [alpha releases may break compatibility](../README.md#limitations).
The [other names](../algodown/README.md#other-names), `mdcode`, `mdc` and `md`, are optional.
