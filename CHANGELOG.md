# Changelog

## 0.1.0-alpha.1 (29 December 2026)

The first public release.

- A standalone C11 compiler checks, formats, builds, runs and tests specs written as numbered English steps, tables
  and maths, or as fenced code.
- The command is `algodown`. `algodown --version` prints the version.
- A spec's file name can have any ending. `.md` is the usual one.
- Packs for 26 targets generate programs, and three experimental packs cover assembly and shaders. See the
  [target tiers](README.md#target-tiers).
- `build --library` writes a module for Python, TypeScript, Go or Rust.
- `import` turns typed scalar Python into specs, and reports what it kept unchanged.
- Calls and changes happen in the same order in every target. The [semantics](docs/semantics.md) describe it.
- Positions in English steps start at one. One below that stops the program with an error.
- A range rule for a whole number needs a bound that is exact. `0..9007199254740993` is an error, because it would be rounded.
- A name that a target reserves gets an underscore in the generated code.
- Errors name the line and suggest a fix. `check --json=v2` adds [stable codes](docs/diagnostics.md#code-index).
- `use:` loads linear algebra and MATLAB helpers, and the elementary functions are portable.
- [How to install it](docs/install.md), and the [known issues](docs/known-issues.md).

**GLSL and HLSL** — Shader source generation and C host generation only. GPU execution is not verified in this release.

**ASM** — Native assembly generation is experimental and architecture-specific.

### Source 0.2 preview

A document with `algodown: 0.2` in its front matter uses the [preview](docs/algodown-0.2.md) of the next version. Its syntax can
still change. Without that line, a document keeps the 0.1 grammar.

- Headings that own their sections, functions defined by expressions or equations, constants tables, typed datasets, units
  that are checked and converted, and External signatures.
- Tests in the document: named checks, tables and CSV files of cases, companion files, tolerances, expected errors,
  `test --list`, `test --filter` and [JSON results](algodown/schema/test-results-v1.schema.json).
- The `science` module, with `is_close` and `read_csv`, without `use:`.
- `check --as-0.2` lists the headings of a 0.1 document that would change their meaning.

## Not in this release

Data documents, deployment with `runs on:` or `--deploy`, training, serving, notebook and MATLAB import, `rpc`, `mcp`, automatic conversion of fenced code to English and
direct GPU dispatch.
