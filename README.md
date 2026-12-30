# Algodown (A!)

Algodown turns one Markdown algorithm specification into tested code in multiple languages.

This alpha is for pure-logic algorithm and library cores. It is not a general-purpose application language, not a sandbox, and not production-certified.

## Why Algodown?

AI can write code faster, and in more languages, than people can reasonably review. Understanding and trusting that code is still
hard. Pseudocode is readable but ambiguous. Programming languages are precise but require specialised knowledge. Algodown bridges
that gap: **one document that people can understand, AI can write and a compiler can turn into executable code.**

Some of the why include:
- **Pseudocode without guesswork.** Readable Markdown with a fixed grammar. If the compiler doesn't understand a step, it reports
  an error rather than guessing.
- **One algorithm, multiple languages.** Generate Python, C, Go, Rust and more from one document, and test implementations against
  the same expected results.
- **Review the logic, not the syntax.** Understand and question an algorithm without knowing the programming language it becomes.
- **Predictable code generation.** A deterministic compiler generates the code, not an LLM. The same specification, compiler
  version and settings produce the same code.
- **Change it once.** Update the algorithm, then regenerate and test its implementations.
- **Move logic between systems.** The same specification can generate C# for Windows, Swift for macOS and Python for a server. You
  build the app around it.

## Where it's heading

These are plans, not promises, and they have no fixed dates.

- **0.1, current release: Try it.** Write, check, test and run an algorithm on your own computer.
- **0.2, in progress: Use it in your project.** Imports between documents, libraries for more languages and stable syntax.
- **0.3: Let your AI use it.** Better diagnostics, editor support and a public benchmark measuring correctness, retries and cost
  per passing program. We'll publish the results, whatever they show. An open question for later: could a smaller AI model that
  specialises in one readable language write more reliable programs?
- **0.4: Bring your existing code.** Convert Python first, then C, and test converted functions against their originals.
- **0.5: Build something complete.** Small applications with files, windows, input and sound on selected targets.

## Yours to use, yours to build on

Algodown is free and open source under the [MIT License](LICENSE). Use it for personal projects, internal enterprise tools or
commercial products. Host it on your own infrastructure, modify it to meet your organisation's security policies, or maintain a
private fork. You don't need our permission, and you don't have to publish your changes. The code you generate belongs to you. If
you share copies of Algodown or its runtime files, keep the licence and copyright notices, including the
[third-party ones](THIRD_PARTY_NOTICES.md).

## A 30-second demo

[Count even numbers](docs/examples/15_count_even.md) checks the integers from 1 through 6. This is the program:

````markdown
---
project: count_even
algodown: 0.1
language: c
---

# Count even numbers

## Main

1. Let *current* be 1.
2. Let *even_count* be 0.
3. While *current* ≤ 6:
   1. If *current* mod 2 = 0:
      1. Increase *even_count* by 1.
   2. Increase *current* by 1.
4. Print "Even numbers:", *even_count*.
````

C, Python and JavaScript each print `Even numbers: 3`, the answer written in the same file.

Numbered English steps are a fixed grammar written in English form. Open-ended English is rejected.
An error names the line and suggests a fix, as in the [diagnostic gallery](docs/diagnostics.md).

## Install

[Download one archive](docs/install.md) for Windows, Linux or macOS and unpack it. It needs no C compiler. On Windows, a
first program runs with nothing else installed. You can also use [pip](docs/install.md#pip), [npm](docs/install.md#npm),
[Scoop](docs/install.md#scoop) or [Homebrew](docs/install.md#homebrew), or [build from source](#build-from-source).

## Build from source

You need a C11 compiler. This example also runs a Python and a JavaScript program, so it needs Python 3 and Node.js.
On Windows, follow the [Windows guide](algodown/README.md#windows).

```sh
sh algodown/build.sh compiler algodown/build
sh algodown/build.sh generators algodown/build/packs c python javascript
for target in c python javascript; do
    algodown/build/algodown run docs/examples/15_count_even.md --target "$target" \
        -o "algodown/build/count-even-demo/$target"
done
```

Compare all three with the answer in the spec:

```sh
algodown/build/algodown test docs/examples/15_count_even.md --target c python javascript -o algodown/build/check-even
```

Put the folder on your `PATH` to type just `algodown` anywhere in this terminal:

```sh
export PATH="$PWD/algodown/build:$PATH"
algodown run docs/examples/15_count_even.md --target python -o algodown/build/count-even-demo/python
```

In a spec, `algodown` is also the tag for [fenced code](docs/language.md), as in ` ```algodown `.

Then follow the [tutorial](docs/tutorial.md).

## Three worked examples

| Example | What it shows |
|---|---|
| [Mixed pixels](docs/examples/flagship/hyperspectral_fcls/README.md) | Recovers four material fractions from noisy synthetic spectra. Generated Python, C and GNU Octave agree with each other, and closely with a separate NumPy solver. |
| [Tourism forecasts](docs/examples/flagship/theta_tourism_monthly/README.md) | Forecasts 24 hidden months for 50 real series. Generated Python, Go and JavaScript agree on all 1,200 forecasts. |
| [Sensor drift](docs/examples/flagship/sensor_core/README.md) | One spec becomes Python, TypeScript, Go and Rust packages. All four pass the same 1,000 test vectors. |

The [generated code](docs/examples/flagship/generated/) is committed so that you can read it.
[EVIDENCE.md](EVIDENCE.md) says how to check each claim.

## Target tiers

- **Tier 1** requires flagship runs, conformance in public CI and generated code committed for inspection. Bugs block the next alpha.
- **Tier 2** requires conformance in public CI. Flagship runs are optional and bugs do not block the next alpha.
- **Experimental** covers generation only. Execution is unclaimed and bugs do not block the next alpha.

| Target | Tier |
|---|---|
| `c` | Tier 1 |
| `go` | Tier 1 |
| `java` | Tier 1 |
| `javascript` | Tier 1 |
| `matlab` | Tier 1 |
| `python` | Tier 1 |
| `rust` | Tier 1 |
| `typescript` | Tier 1 |
| `bash` | Tier 2 |
| `cpp` | Tier 2 |
| `csharp` | Tier 2 |
| `dart` | Tier 2 |
| `gdscript` | Tier 2 |
| `julia` | Tier 2 |
| `kotlin` | Tier 2 |
| `lua` | Tier 2 |
| `mojo` | Tier 2 |
| `objc` | Tier 2 |
| `perl` | Tier 2 |
| `php` | Tier 2 |
| `powershell` | Tier 2 |
| `r` | Tier 2 |
| `ruby` | Tier 2 |
| `scala` | Tier 2 |
| `swift` | Tier 2 |
| `zig` | Tier 2 |
| `asm` | Experimental |
| `glsl` | Experimental |
| `hlsl` | Experimental |

**GLSL and HLSL** — Shader source generation and C host generation only. GPU execution is not verified in this release.

**ASM** — Native assembly generation is experimental and architecture-specific.

[Targets](docs/targets.md) lists language versions and the features each one supports.

## Limitations

- **This is an alpha.** Releases may break language, CLI and generated-code compatibility. Nothing is promised before
  1.0. To protect a project, keep the release you used and commit the generated code.
- **Public CI covers only part of the list.** [It passed](https://github.com/AyansProjects/algodown/actions/runs/52563624810)
  on 29 December 2026 with Tier 1 on Linux and macOS. It skips a Tier 2 target when the machine lacks its tools. The
  fixtures also passed locally on macOS arm64, Windows 11 x64 and Linux x86_64 under WSL, each with the targets whose
  tools were installed. The [known issues](docs/known-issues.md#platforms) list the exceptions.
- **You need the target's own tools** to run a program, such as Python 3.9 or later for Python.
- **Generated code runs with your full privileges.** Read the [security model](docs/security-model.md), and review
  `## Native:` code before you run a spec.
- **A few targets differ at the edges.** The [known issues](docs/known-issues.md) list each one.
- **The ecosystem is small.** See [how Algodown compares](docs/comparison.md) before you choose it.

## Not in this release

- Data documents (`## Data`), and deployment with `runs on:` or `build --deploy`. The source still holds early code for
  both. It is unsupported.
- `## Model` and `## API` sections, training, serving, remote data sources and notebook generation.
- The `rpc` and `mcp` commands and automatic conversion of fenced code into English.
- Direct GPU dispatch.

## Source 0.2 preview

With `algodown: 0.2` in the front matter, a document can define functions as equations, check and convert units, read typed
CSV data, and hold its own tests: named checks, tables of cases, tolerances and expected errors. Start with the
[0.2 guide](docs/algodown-0.2.md). Without that line, a document keeps the 0.1 grammar. The preview uses the same compiler
and packs. See its [results for each target](docs/targets.md#source-02-preview).

## Documentation

- **Learn:** [tutorial](docs/tutorial.md) · [examples](docs/examples/README.md) · [diagnostic gallery](docs/diagnostics.md)
- **Look up:** [language](docs/language.md) · [English grammar](docs/english-grammar.md) · [semantics](docs/semantics.md) ·
  [targets](docs/targets.md) · [compiler guide](algodown/README.md)
- **Decide:** [comparison](docs/comparison.md) · [known issues](docs/known-issues.md) ·
  [security model](docs/security-model.md) · [fork or vendor](docs/fork-and-vendor.md)
- **For AI agents:** [guide](docs/for-agents.md) · [llms.txt](docs/llms.txt)

## Contributing

You are welcome to help Algodown grow: a new target, a library function, a fix, a test or a clearer page. Start with the
[contribution guide](CONTRIBUTING.md) and the [code of conduct](CODE_OF_CONDUCT.md). Report vulnerabilities
through [SECURITY.md](SECURITY.md). To cite Algodown, use [CITATION.cff](CITATION.cff).

## License

[MIT](LICENSE), with [third-party notices](THIRD_PARTY_NOTICES.md). See [what that means for you](#yours-to-use-yours-to-build-on).
