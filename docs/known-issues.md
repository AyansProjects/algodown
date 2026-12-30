# Known issues

As of 29 December 2026, for `0.1.0-alpha.1`. Tier 1 bugs block the next alpha.
See the [target tiers](../README.md#target-tiers).

## Tier 1

| Target | Issue | What to do |
|---|---|---|
| `javascript` | Input and files need Node 20.16 (or 22.3 in version 22). Everything else runs on Node 18. | Use a newer Node |
| `matlab` | `matlab -batch` gives a program no arguments and no standard input. | Read a text file instead |
| `matlab` | With a Home license, MATLAB prints a notice before the output, so `algodown test` reports a difference. | Compare the output yourself |
| `java` | On Windows, arguments outside the system code page arrive as `?`. | Read them from a file |
| `c` | A program that converts numbers with `text` and is generated without the full runtime gives MSVC warning C4702 at `/W4`. The program is right; it fails to build only if you add `/WX`. | Leave out `/WX` |

## Tier 2

| Target | Issue |
|---|---|
| `cpp` | Needs C++20 and `<concepts>`. GCC 9 and Clang 10, on Ubuntu 20.04, are too old. On a Mac, Apple's compiler needs macOS 26 or later. |
| `bash` | Before Bash 4.2, as on macOS, each list, dict, set and object made slows down later access to all of them, so a program that makes tens of thousands is slow. |
| `bash` | On Windows, in Git's Bash, a character outside the first 65,536, such as 😀, counts as two. Lengths and positions in such a text are wrong **without an error**. |
| `perl` | Needs Perl 5.34, for `try`. |
| `ruby` | On Windows, Ruby expands `*`, `?` and `[` in an argument into file names. |
| `lua` | On Windows, every non-ASCII argument arrives wrong. |
| `kotlin`, `scala` | On Windows, arguments outside the system code page arrive as `?`. |
| `swift`, `mojo` | `min` and `max` of two arguments may differ from Python for zeros of opposite sign. |

## Compiler

- It needs about 1 MB of stack for the deepest nesting it accepts, and can crash with less, as after `ulimit -s 128`.
  Linux and macOS give 8 MB, and the Windows build asks for the same.
- It runs once and leaves its memory to the system at exit, so LeakSanitizer reports leaks when they are switched on.

- In a 0.1 document, an object's list, dictionary or set beside a call that changes it, as in `total(b.xs, b.grow())`, gives
  **a wrong result without an error** in some targets, such as Swift, when it is inside a branch of a conditional expression,
  a comprehension or a lambda. The target passes the items from before the call. Store the call's result in a variable
  first. A 0.2 document gets an error that says so.

## Platforms

What was run, and where. "All fixtures" means the [conformance fixtures](../algodown/conformance/) that apply.

| System | Ran | Not run |
|---|---|---|
| macOS arm64 | All fixtures on each target | HLSL with `dxc`: glslang checked it, which has no 64-bit integers |
| Windows 11 x64 | The fixtures on 22 targets. One fails on each of `bash`, `lua` and `matlab`, for the reasons above | `typescript`, `swift`, `objc`, `mojo` |
| Linux x86_64, Ubuntu 26.04 under WSL | C, C++, Go, Rust, Python, Perl, Bash, assembly, and MATLAB code with Octave | The other targets |

All of these runs are from 29 December 2026.

[Public CI](../EVIDENCE.md) runs Tier 1 on Linux and macOS, and skips a Tier 2 target when the machine lacks its tools.

A Linux archive works only with the glibc it was built on or later: one built on
Ubuntu 20.04 ran on five distributions, and one built on
Ubuntu 22.04 does not start on 20.04.

## Source 0.2 preview

The guide has the [status and limits](algodown-0.2.md#status-and-limits). The ones you are most likely to meet:

- One dataset holds at most 256 KiB. Read larger files when the program runs.
- Temperatures in °C or °F can't be converted. Use K.
- Tables of cases hold numbers, text and Booleans. Use a named test for lists, records and optional values.
- Tests don't work in shader and `parallel_range` programs.
- `algodown test` fails for every test on `matlab` with MATLAB itself, which gives a program no arguments. Use GNU Octave.
- On Windows, `algodown test --target cpp` needs GCC or Clang, as `algodown run` does.
