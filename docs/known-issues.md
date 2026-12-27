# Known issues

As of 24 December 2026, for the `0.1.0-alpha.1` candidate. Tier 1 bugs block the next alpha.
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
| `cpp` | Needs C++20 and `<concepts>`. GCC 9 and Clang 10, on Ubuntu 20.04, are too old. |
| `bash` | Before Bash 4.2, as on macOS, each list, dict, set and object made slows down later access to all of them, so a program that makes tens of thousands is slow. |
| `perl` | Needs Perl 5.34, for `try`. |
| `ruby` | On Windows, Ruby expands `*`, `?` and `[` in an argument into file names. |
| `lua` | On Windows, every non-ASCII argument arrives wrong. |
| `kotlin`, `scala` | On Windows, arguments outside the system code page arrive as `?`. |
| `swift`, `mojo` | `min` and `max` of two arguments may differ from Python for zeros of opposite sign. |
| `mojo` | Not run since the range loop, evaluation order and `min`/`max` changes. |

## Compiler

- It needs about 1 MB of stack for the deepest nesting it accepts, and can crash with less, as after `ulimit -s 128`.
  Linux and macOS give 8 MB, and the Windows build asks for the same.
- It runs once and leaves its memory to the system at exit, so LeakSanitizer reports leaks when they are switched on.

## Platforms

What was run, and where. "All fixtures" means the [conformance fixtures](../algodown/conformance/) that apply.

| System | Ran | Not run |
|---|---|---|
| macOS arm64 | All fixtures on eleven targets, on 24 December 2026 | The other targets since 13 December 2026 |
| Windows 11 x64 | All fixtures on 23 targets, on 23 December | `swift`, `objc`, `mojo` |
| Linux x86_64, under WSL | C, C++, Python, Bash, Perl and assembly, on 23 December | The other targets |

The Windows and Linux runs were before the changes of 24 December to position checks and error messages, and those of
26 December to the command name, text searches and Windows arguments.

Public CI has not passed yet. A Linux archive works only with the glibc it was built on or later: one built on
Ubuntu 20.04 ran on five distributions, and one built on
Ubuntu 22.04 does not start on 20.04.
