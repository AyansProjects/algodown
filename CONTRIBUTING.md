# Contributing

Contributions of all kinds are welcome: compiler work in C11, language generators, standard-library specs, importers,
conformance tests, documentation and bug reports.

## Report a bug or ask a question

Open an issue. For a bug, include the spec, the command, its output, `mdcode targets` and your system. Look at the
[known issues](docs/known-issues.md) first. For a security problem, use [SECURITY.md](SECURITY.md) and never a public
issue. Support is best-effort, and Tier 1 bugs come first.

## Build and test

You need a C11 compiler. From the repository root:

```sh
sh mdcode/build.sh compiler mdcode/build
sh mdcode/build.sh generators mdcode/build/packs c python
sh mdcode/tests/conformance.sh
```

`conformance.sh` runs each target whose tools it finds and names the ones it skips. `--require-all` makes a missing
tool an error. On Windows, run `mdcode\tests\windows.ps1` from an x64 Developer PowerShell.

| Change | Where | Checks |
|---|---|---|
| Markdown, type checking or language behaviour | [`mdcode/core/`](mdcode/core/) | `sh mdcode/tests/conformance.sh` |
| Code generation | [`mdcode/languages/<id>/`](mdcode/languages/) | Conformance with that target's tools, and `sh mdcode/tests/regenerate.sh` |
| A new pack | [Add a generator](mdcode/README.md#add-a-generator) | Generate and run the fixtures that apply |
| Packaging | `mdcode/package.sh`, `mdcode/package.ps1` | `mdcode/tests/packages.sh` or `mdcode/tests/packages.ps1` |
| Docs and examples | `docs/`, `README.md` | `sh mdcode/tests/docs.sh` (needs Python 3 and Node.js) |

[How the compiler is organised](mdcode/README.md#how-the-compiler-is-organised) explains the parts.

## What a change needs

- A [conformance fixture](mdcode/conformance/) or a regression test for any change to language behaviour or
  diagnostics. Work out the expected output by hand. Changes to expected outputs need maintainer review.
- Identical output on every target that supports the feature, and an error at the spec's line where one can't.
- Small, focused commits, signed off with `git commit -s` under the
  [Developer Certificate of Origin](https://developercertificate.org/).

Code written with AI assistants is welcome and held to the same standard. You are responsible for reviewing it.

## Deeper checks

Run these after changing a parser, the checker or a backend.

- **Sanitizers.** `MDCODE_SANITIZE=address,undefined sh mdcode/tests/conformance.sh`
- **Parser fuzzing.** `sh mdcode/tests/fuzz/parsers.sh`, with a clang that has libFuzzer. An input that finds a bug is
  kept in `mdcode/tests/parser/regressions/` as a test.
- **Differential tests.** [`differential.sh`](mdcode/tests/fuzz/differential.sh) compares targets on random programs.
- **C and C++ arithmetic.** `sh mdcode/tests/profiles.sh`, and `sh mdcode/tests/tensors.sh` for vectors and matrices.
- **Generated copies.** `sh mdcode/tests/regenerate.sh`. If a difference is meant, replace the committed copies.
- **The feature table.** `python3 mdcode/tests/conformance_report.py --compiler mdcode/build/mdcode --output conformance.json`
  runs every fixture. Add `--matrix conformance.json --output docs/targets.md` to update the table from it.

## Add to the standard library

Write the function in a module's `## Functions`, with a description, and call it in the module's `## Main`. Work out the
answer independently, then update the module's `.txt` file and the [list of functions](docs/language.md#standard-library).

## Where to start

A conformance fixture, a standard-library function or a fix to one target's pack makes a good first change. Look for
issues labelled `good first issue`, or `pack: <target>` for a language you know.

## Not in this release

The source still holds early code for Data documents and deployment. If you change it, run
`python3 mdcode/tests/data/parity.py pandas sqlite` for Data documents, and
`python3 mdcode/tests/deployment.py` with the packs installed for deployment.
