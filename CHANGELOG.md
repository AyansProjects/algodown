# Changelog

## Unreleased

The candidate for `0.1.0-alpha.1`, the first public release.

- A standalone C11 compiler checks, formats, builds, runs and tests specs written as numbered English steps, tables
  and maths, or as fenced code.
- The command is `algodown`. `mdcode`, `mdc` and `md` are [other names](algodown/README.md#other-names) for it.
- A spec's file name can have any ending. `.md` is the usual one.
- Packs for 26 targets generate programs, and three experimental packs cover assembly and shaders. See the
  [target tiers](README.md#target-tiers).
- `build --library` writes a module for Python, TypeScript, Go or Rust.
- `import` turns typed scalar Python into specs, and reports what it kept unchanged.
- Positions in English steps start at one. One below that stops the program with an error.
- Errors name the line and suggest a fix. `check --json=v2` adds [stable codes](docs/diagnostics.md#code-index).
- `use:` loads linear algebra and MATLAB helpers, and the elementary functions are portable.
- [How to install it](docs/install.md), and the [known issues](docs/known-issues.md).

**GLSL and HLSL** — Shader source generation and C host generation only. GPU execution is not verified in this release.

**ASM** — Native assembly generation is experimental and architecture-specific.

## Not in this release

Data documents, deployment with `runs on:` or `--deploy`, training, serving, notebook and MATLAB import, `rpc`, `mcp`, automatic conversion of fenced code to English and
direct GPU dispatch.
