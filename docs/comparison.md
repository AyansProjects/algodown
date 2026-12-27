# How Algodown compares

These are descriptions of the approaches, not measurements of other tools.

| | Algodown | Hand-maintained ports | Haxe | Restricted-subset transpilers | LLM porting |
|---|---|---|---|---|---|
| **Source form** | A Markdown document: numbered English steps, maths and the expected output | One codebase for each language | A programming language of its own | A limited part of an existing language | Existing code or a description |
| **Targets** | 29, in [three tiers](../README.md#target-tiers) | Any you can staff | Several languages and its own runtimes | Usually one or a few | Any the model writes |
| **Parity guarantee** | The same compiler checks and tests every target against one expected output. [Permitted differences](semantics.md#permitted-differences) are listed | None beyond your shared tests | One compiler; some behaviour depends on the target | Depends on the tool | None: every run can differ and needs review |
| **Ecosystem access** | **Weak.** No package manager. Libraries are reached through `## Native:` code, written once per target | Full | Its own library ecosystem and bindings | Usually only what the subset allows | Full |
| **Lock-in** | Low: the generated code is readable and [yours to keep](fork-and-vendor.md) | None | The source is Haxe | Varies | None |
| **Maturity** | **Lowest here.** An alpha that may change without notice | As mature as your code | In use for many years | Varies | New, and it changes with each model |

**Where Algodown loses.** It has almost no ecosystem, few users and no record in production. If you need libraries, a
user interface, networking or long-term stability, write ports by hand or use an established language such as Haxe.

**Where it helps.** A small piece of pure logic, such as a formula, a validation rule or a scoring routine,
must behave the same in several languages, and people who don't write code need to read the rule.
