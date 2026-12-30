# Install a release

To install an archive, you need neither a C compiler nor this repository. You can also use [pip](#pip), [npm](#npm),
[Scoop](#scoop) or [Homebrew](#homebrew), or [build from source](../README.md#build-from-source).
If you already have an archive and its `SHA256SUMS`, open a terminal in their folder and skip only the download.

Each archive holds the compiler and every language pack. Unpack it where you like. To remove Algodown, delete the
folder: nothing else on your system changes.

## pip

On Windows x64, macOS 11 or later on Apple silicon, or Linux x86_64 with glibc 2.31 or later, with Python 3.9 or later:

```sh
python -m pip install algodown
```

It holds the same compiler and language packs as the archive, and needs no C compiler. To remove it, run
`python -m pip uninstall algodown`.

On macOS and Linux, the command may be `python3`. If it says `externally-managed-environment`, as with Homebrew's Python,
use [pipx](https://pipx.pypa.io): `pipx install algodown`, and `pipx uninstall algodown` to remove it.

## npm

On the same systems, with Node.js 18 or later:

```sh
npm install -g algodown
```

It holds the same compiler and language packs too. To remove it, run `npm uninstall -g algodown`.

## Scoop

On Windows x64 with [Scoop](https://scoop.sh):

```powershell
scoop bucket add algodown https://github.com/AyansProjects/algodown
scoop install algodown/algodown
```

To remove it, run `scoop uninstall algodown`.

## Homebrew

On macOS or Linux with [Homebrew](https://brew.sh). It builds Algodown from source, so it also needs a C compiler. On
macOS, that is Apple's Command Line Tools.

```sh
brew tap AyansProjects/algodown https://github.com/AyansProjects/algodown
brew install AyansProjects/algodown/algodown
```

`algodown --version` then prints the version. This was tested on Apple silicon, and not on Linux or an Intel Mac. To remove it:

```sh
brew uninstall algodown
brew untap AyansProjects/algodown
```

## Windows

Windows 10 or 11, x64. Paste this into PowerShell:

```powershell
$name = 'algodown-v0.1.0-alpha.1-windows-x64-all.zip'
```

Download the archive:

```powershell
$from = 'https://github.com/AyansProjects/algodown/releases/download/v0.1.0-alpha.1'
Invoke-WebRequest "$from/$name" -OutFile $name
Invoke-WebRequest "$from/SHA256SUMS" -OutFile SHA256SUMS
```

Check the archive and unpack it. This stops if the file is not the one that was released.

```powershell
$expected = ((Select-String $name SHA256SUMS -SimpleMatch).Line -split ' ')[0]
if ((Get-FileHash $name).Hash -ne $expected) { throw 'The download is damaged. Delete it and try again.' }
Expand-Archive $name -DestinationPath algodown
```

Write a first spec and run it. Windows already has everything the `powershell` target needs.

```powershell
@'
---
project: first
---

## Main

1. Let *total* be 0.
2. For each *i* from 1 to 4:
   1. Increase *total* by *i*.
3. Print "Total:", *total*.
'@ | Set-Content first.md -Encoding UTF8
.\algodown\algodown.exe run first.md --target powershell
```

The last line is `Total: 10`.

`algodown.exe` is not signed, so Windows may warn before it starts it. Check the download as above before you
allow it.

## Linux

x86_64 with glibc:

```sh
name=algodown-v0.1.0-alpha.1-linux-x64-all.tar.gz
```

Download the archive:

```sh
from=https://github.com/AyansProjects/algodown/releases/download/v0.1.0-alpha.1
curl -fLO "$from/$name"
curl -fLO "$from/SHA256SUMS"
```

Check the archive and unpack it:

```sh
grep "$name" SHA256SUMS | sha256sum -c - && mkdir algodown && tar -xzf "$name" -C algodown
```

Write a first spec and run it. The `bash` target needs only Bash 3.2 or later and `awk`.

```sh
cat > first.md <<'SPEC'
---
project: first
---

## Main

1. Let *total* be 0.
2. For each *i* from 1 to 4:
   1. Increase *total* by *i*.
3. Print "Total:", *total*.
SPEC
./algodown/algodown run first.md --target bash
```

The last line is `Total: 10`.

## macOS

macOS 11 or later on Apple silicon. Follow the Linux steps with `name=algodown-v0.1.0-alpha.1-darwin-arm64-all.tar.gz`, and
check it with `shasum -a 256 -c -` in place of `sha256sum -c -`. The example runs on the Bash 3.2 that comes with macOS.

`algodown` is not signed. Unpacked in Terminal as above, it starts without a warning. macOS may block it if you unpack the
download in Finder.

## Next

- To run a spec in another language, install that language's own tools. See the [language
  versions](targets.md#language-versions) and the [known issues](known-issues.md).
- Read [what Algodown runs on your computer](security-model.md) before you run someone else's spec.
- Go on with the [tutorial](tutorial.md#1-a-first-program).
