# Fork or vendor mdcode

You never need this project to keep going in order to keep your programs.

- **Generated code is yours.** User programs and the code generated from them belong to the user. The runtime
  files copied beside them, such as `mdc.h` or `mdc.py`, are under the [MIT licence](../LICENSE): keep their notice.
- **The generated code does not need mdcode.** Commit it, build it with the target's own tools and edit it.
- **The compiler is plain C11** without third-party libraries. It builds offline.

## Build from a copy

You need a C11 compiler and a shell. From the repository root:

```sh
sh mdcode/build.sh compiler mdcode/build
sh mdcode/build.sh generators mdcode/build/packs $(sh mdcode/build.sh targets)
sh mdcode/tests/conformance.sh --emit-to mdcode/build/emitted
sh mdcode/tests/conformance.sh --run-from mdcode/build/emitted c
```

The third command generates every fixture for every target, and the fourth compiles and compares the C programs.
On Windows, use `mdcode\build.ps1` as in the [Windows guide](../mdcode/README.md#windows).

## Check that your copy generates the same code

The [flagship programs](examples/flagship/generated/) are committed. Generate them again and compare:

```sh
sh mdcode/tests/regenerate.sh
```

This writes nothing in the repository. It passes only if every generated file is byte for byte the same, twice.

## Vendor only what you use

Keep the `mdcode` executable, `packs/mdcode-<target>.so` for your targets, `LICENSE` and
`THIRD_PARTY_NOTICES.md`. Pin a release: [alpha releases may break compatibility](../README.md#limitations).
