# Contributing

Contributions of all kinds are welcome: compiler work in C11, language generators, standard-library specs, importers,
conformance tests, documentation and bug reports.

## Report a bug or ask a question

Open an issue. For a bug, include the spec, the command, its output, `algodown targets` and your system. Look at the
[known issues](docs/known-issues.md) first. For a security problem, use [SECURITY.md](SECURITY.md) and never a public
issue. Support is best-effort, and Tier 1 bugs come first.

## Build and test

You need a C11 compiler. From the repository root:

```sh
sh algodown/build.sh compiler algodown/build
sh algodown/build.sh generators algodown/build/packs c python
sh algodown/tests/conformance.sh
```

`conformance.sh` runs each target whose tools it finds and names the ones it skips. `--require-all` makes a missing
tool an error. On Windows, run `algodown\tests\windows.ps1` from an x64 Developer PowerShell.

| Change | Where | Checks |
|---|---|---|
| Markdown, type checking or language behaviour | [`algodown/core/`](algodown/core/) | `sh algodown/tests/conformance.sh` |
| Code generation | [`algodown/languages/<id>/`](algodown/languages/) | Conformance with that target's tools, and `sh algodown/tests/regenerate.sh` |
| A new pack | [Add a generator](algodown/README.md#add-a-generator) | Generate and run the fixtures that apply |
| Packaging | `algodown/package.sh`, `algodown/package.ps1` | `algodown/tests/packages.sh` or `algodown/tests/packages.ps1` |
| Docs and examples | `docs/`, `README.md` | `sh algodown/tests/docs.sh` (needs Python 3 and Node.js) |

[How the compiler is organised](algodown/README.md#how-the-compiler-is-organised) explains the parts.

## What a change needs

- A [conformance fixture](algodown/conformance/) or a regression test for any change to language behaviour or
  diagnostics. Work out the expected output by hand. Changes to expected outputs need maintainer review.
- Identical output on every target that supports the feature, and an error at the spec's line where one can't.
- Small, focused commits, signed off with `git commit -s` under the
  [Developer Certificate of Origin](https://developercertificate.org/).

Code written with AI assistants is welcome and held to the same standard. You are responsible for reviewing it.

## Deeper checks

Run these after changing a parser, the checker or a backend.

- **Sanitizers.** `ALGODOWN_SANITIZE=address,undefined sh algodown/tests/conformance.sh`
- **Parser fuzzing.** `sh algodown/tests/fuzz/parsers.sh`, with a clang that has libFuzzer. An input that finds a bug is
  kept in `algodown/tests/parser/regressions/` as a test.
- **Differential tests.** [`differential.sh`](algodown/tests/fuzz/differential.sh) compares targets on random programs.
- **C and C++ arithmetic.** `sh algodown/tests/profiles.sh`, and `sh algodown/tests/tensors.sh` for vectors and matrices.
- **Generated copies.** `sh algodown/tests/regenerate.sh`. If a difference is meant, replace the committed copies.
- **The feature table.** `python3 algodown/tests/conformance_report.py --compiler algodown/build/algodown --output conformance.json`
  runs every fixture. Add `--matrix conformance.json --output docs/targets.md` to update the table from it.

## Add to the standard library

Write the function in a module's `## Functions`, with a description, and call it in the module's `## Main`. Work out the
answer independently, then update the module's `.txt` file and the [list of functions](docs/language.md#standard-library).

## Where to start

A conformance fixture, a standard-library function or a fix to one target's pack makes a good first change. Look for
issues labelled `good first issue`, or `pack: <target>` for a language you know.

## Not in this release

The source still holds early code for Data documents and deployment. If you change it, run
`python3 algodown/tests/data/parity.py pandas sqlite` for Data documents (it needs pandas), and
`python3 algodown/tests/deployment.py` with the packs installed for deployment.
