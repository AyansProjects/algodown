param([string]$Compiler = 'cl.exe')

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$work = Join-Path ([IO.Path]::GetTempPath()) "algodown native $([Guid]::NewGuid())"
$packDir = Join-Path $work 'packs'
$noTools = Join-Path $work 'no tools'
$originalPath = $env:PATH
$originalPackDir = $env:ALGODOWN_PACK_DIR
$originalCompiler = $env:ALGODOWN_COMPILER

function Invoke-Checked {
    param([string]$Tool, [string[]]$ToolArguments)
    & $Tool @ToolArguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Tool failed with exit code $LASTEXITCODE"
    }
}

New-Item -ItemType Directory -Path $work, $packDir, $noTools | Out-Null
Push-Location $work
try {
    $flags = @('/nologo', '/std:c11', '/utf-8', '/W4', '/WX', '/MT', '/D_CRT_SECURE_NO_WARNINGS')
    # A program the C backend wrote has its runtime, mdc.c, beside it. Like the pack's own build (-w), it is
    # compiled without warnings; a program from the scalar generator is one file and keeps /W4 /WX.
    function Get-CProgram([string]$Directory, [string]$Name) {
        $runtime = Join-Path $Directory 'mdc.c'
        if (Test-Path -LiteralPath $runtime) {
            return ($flags | Where-Object { $_ -notin @('/W4', '/WX') }) + @('/w', (Join-Path $Directory "$Name.c"), $runtime)
        }
        return $flags + @((Join-Path $Directory "$Name.c"))
    }
    & "$root\algodown\build.ps1" -Component compiler -Destination $work -Compiler $Compiler

    $spec = Join-Path $work 'résumé.md'
    Copy-Item -LiteralPath "$root\docs\examples\01_hello_world.md" -Destination $spec
    $exe = Join-Path $work 'algodown.exe'
    $output = Join-Path $work 'generated output\résumé\c'

    $env:PATH = $noTools
    $env:ALGODOWN_PACK_DIR = ''
    Invoke-Checked $exe @('check', $spec)
    $version = [regex]::Match([IO.File]::ReadAllText("$root\algodown\sbom.spdx.json"), '"versionInfo": "([^"]+)"').Groups[1].Value
    if ((Invoke-Checked $exe @('--version')) -cne "algodown $version") { throw '--version and sbom.spdx.json differ' }
    foreach ($ending in '.algo', '.mdc', '.txt', '') {
        $named = Join-Path $work "résumé$ending"
        Copy-Item -LiteralPath $spec -Destination $named
        Invoke-Checked $exe @('check', $named)
    }
    # Windows PowerShell 5.1 saves UTF-8 with a byte order mark.
    $marked = Join-Path $work 'marked.md'
    [IO.File]::WriteAllText($marked, [IO.File]::ReadAllText("$root\docs\examples\15_count_even.md"), [Text.UTF8Encoding]::new($true))
    Invoke-Checked $exe @('check', $marked)
    $env:PATH = $originalPath
    & "$root\algodown\build.ps1" -Component generators -Destination $packDir -Compiler $Compiler -Targets c
    Remove-Item Env:ALGODOWN_PACK_DIR -ErrorAction SilentlyContinue
    $env:PATH = $noTools
    Invoke-Checked $exe @('build', $spec, '--target', 'c', '-o', $output)
    Invoke-Checked $exe @('build', $spec, '--target', 'c', '-o', $output)
    # Nothing that a build writes can replace the spec itself, whatever the letter case.
    $own = Join-Path $work 'café own'
    New-Item -ItemType Directory -Path $own | Out-Null
    foreach ($case in @(@('01_hello_world.md', 'build', 'hello_world.c'), @('01_hello_world.md', 'run', 'hello_world.exe'))) {
        $named = Join-Path $own $case[2]
        Copy-Item -LiteralPath "$root\docs\examples\$($case[0])" -Destination $named
        $message = & $exe $case[1] $named --target c -o $own.ToUpper() 2>&1 | Out-String
        if ($LASTEXITCODE -ne 1 -or $message -notlike '*this would overwrite the spec*' -or
            (Get-FileHash $named).Hash -ne (Get-FileHash "$root\docs\examples\$($case[0])").Hash) {
            throw "$($case[1]) must not replace its own spec: $message"
        }
        Remove-Item -LiteralPath $named
    }
    # C libraries print "%a" differently. Generated numbers must read the same as on Linux and macOS.
    Invoke-Checked $exe @('build', "$root\algodown\tests\gpu.md", '--target', 'c', '-o', (Join-Path $work 'numbers'))
    if (-not (Select-String -LiteralPath (Join-Path $work 'numbers\gpu.c') -SimpleMatch '0x1.4p+1' -Quiet)) {
        throw 'A number in the generated C is not written as on other systems'
    }
    # A linked native file is copied into the build, so a link must not bring in a file from outside the spec's folder.
    # A junction needs no administrator rights, unlike a symbolic link. interface.sh covers links to files.
    $native = Join-Path $work 'café native'
    $outside = Join-Path $work 'café native outside' # the folder's name is the start of this one's
    New-Item -ItemType Directory -Path "$native\lib", $outside | Out-Null
    [IO.File]::WriteAllText("$native\lib\real.c", "static int64_t twice(int64_t x) { return x * 2; }`n")
    [IO.File]::WriteAllText("$outside\real.c", "/* PRIVATE */`n")
    New-Item -ItemType Junction -Path "$native\folder" -Target $outside | Out-Null
    New-Item -ItemType Junction -Path "$native\inside" -Target "$native\lib" | Out-Null
    New-Item -ItemType Junction -Path "$work\linked folder" -Target $native | Out-Null
    foreach ($case in @(@('lib', 0), @('inside', 0), @('folder', 1))) {
        $lines = @('---', 'project: linked', 'language: c', '---', '', '## Native: twice', '', '```algodown',
            'def twice(x: int) -> int: ...', '```', '', "- c: ``$($case[0])/real.c``", '', '## Main', '', '1. Print `twice(21)`.')
        [IO.File]::WriteAllText("$native\spec.md", ($lines -join "`n") + "`n")
        foreach ($folder in @($native, "$work\linked folder")) {
            $built = Join-Path $work "native $($case[0]) $([IO.Path]::GetFileName($folder))"
            & $exe build "$folder\spec.md" --target c -o $built
            if ($LASTEXITCODE -ne $case[1]) { throw "Unexpected exit code $LASTEXITCODE for a native file in $($case[0])" }
            if ((Test-Path -LiteralPath "$built\real.c") -ne ($case[1] -eq 0)) {
                throw "A native file in $($case[0]) was not handled as expected"
            }
        }
    }
    # Windows PowerShell 5.1 follows a junction when it deletes a folder, so remove them here.
    foreach ($junction in @("$native\folder", "$native\inside", "$work\linked folder")) { [IO.Directory]::Delete($junction) }
    $env:PATH = $originalPath

    Invoke-Checked $Compiler (@('/Fe:hello.exe') + (Get-CProgram $output 'hello_world'))
    $actual = Invoke-Checked (Join-Path $work 'hello.exe') @()
    if ($actual -cne 'Hello, world!') {
        throw "Unexpected output from generated C: $actual"
    }

    $pythonSource = Join-Path $work 'source é.py'
    [IO.File]::WriteAllText($pythonSource, "def double(x: int) -> int:`n    return x * 2`n`nprint(double(21))`n")
    $imported = Join-Path $work 'python import\résultats'
    $env:PATH = $noTools
    Invoke-Checked $exe @('import', $pythonSource, '--from', 'python', '-o', $imported)
    if ((Get-FileHash -LiteralPath $pythonSource).Hash -ne
        (Get-FileHash -LiteralPath "$imported\original\source é.py").Hash) {
        throw 'Python import did not preserve the source bytes.'
    }
    Invoke-Checked $exe @('build', "$imported\specs\source é.md", '--target', 'c', '-o', "$imported\c")
    $env:PATH = $originalPath
    Invoke-Checked $Compiler (@('/Fe:imported.exe') + (Get-CProgram "$imported\c" 'py_source___'))
    if ((Invoke-Checked (Join-Path $work 'imported.exe') @()) -cne '42') {
        throw 'Unexpected output from imported Python.'
    }

    # The C backend's programs, built by `algodown run`, against the outputs conformance.sh checks on
    # POSIX: the conformance fixtures (with their arguments, input and expected error), the CPU fixtures and the
    # semantics fixture. A line end the program writes as \r\n counts as \n, as in `algodown test`.
    $env:ALGODOWN_PACK_DIR = $packDir
    function Invoke-Program([string]$File, [string[]]$Arguments, [string]$InputPath) {
        $info = [Diagnostics.ProcessStartInfo]::new($File)
        foreach ($argument in $Arguments) { $info.ArgumentList.Add($argument) }
        $info.UseShellExecute = $false
        $info.WorkingDirectory = $work # .NET does not follow Push-Location, and input_output writes files
        $info.RedirectStandardInput = $true
        $info.RedirectStandardOutput = $true
        $info.RedirectStandardError = $true
        $process = [Diagnostics.Process]::Start($info)
        $stdout = [IO.MemoryStream]::new()
        $copy = $process.StandardOutput.BaseStream.CopyToAsync($stdout)
        $stderr = $process.StandardError.ReadToEndAsync()
        if ($InputPath) {
            $bytes = [IO.File]::ReadAllBytes($InputPath)
            $process.StandardInput.BaseStream.Write($bytes, 0, $bytes.Length)
        }
        $process.StandardInput.Close()
        $process.WaitForExit()
        $copy.Wait()
        $text = [Text.Encoding]::UTF8.GetString($stdout.ToArray()).Replace("`r`n", "`n")
        return @{ Code = $process.ExitCode; Out = $text; Err = $stderr.Result }
    }
    $fixtures = @(Get-ChildItem -LiteralPath "$root\algodown\conformance" -Filter '*.md' | Sort-Object Name |
        ForEach-Object FullName)
    $fixtures += @('flow', 'constants', 'floats', 'gpu') | ForEach-Object { "$root\algodown\tests\$_.md" }
    # `algodown run` prefers a GCC-style compiler. Without those on PATH it uses cl.exe; with them, as on GitHub's
    # machines, the same programs must give the same results.
    $msvcPath = @($originalPath -split ';' | Where-Object {
        $folder = $_
        $folder -and -not ('cc', 'gcc', 'clang' | Where-Object { Test-Path -LiteralPath "$folder\$_.exe" })
    }) -join ';'
    $compilerPaths = [ordered]@{ 'cl' = $msvcPath }
    if ('cc', 'gcc', 'clang' | Where-Object { Get-Command "$_.exe" -CommandType Application -ErrorAction SilentlyContinue }) {
        $compilerPaths['gcc or clang'] = $originalPath
    }
    foreach ($chosen in $compilerPaths.Keys) {
        $env:PATH = $compilerPaths[$chosen]
        foreach ($fixture in $fixtures) {
            $stem = $fixture -replace '\.md$', ''
            $runArguments = @('run', $fixture, '--profile', 'exact', '--target', 'c', '-o',
                (Join-Path $work "run $chosen $([IO.Path]::GetFileName($stem))"))
            if (Test-Path -LiteralPath "$stem.args") {
                $runArguments += @('--') + @(Get-Content -LiteralPath "$stem.args" -Encoding utf8)
            }
            $inputPath = if (Test-Path -LiteralPath "$stem.in") { "$stem.in" } else { $null }
            $result = Invoke-Program $exe $runArguments $inputPath
            $expected = [IO.File]::ReadAllText("$stem.txt")
            $expectedCode = if (Test-Path -LiteralPath "$stem.err") { 1 } else { 0 }
            if ($result.Code -ne $expectedCode -or $result.Out -cne $expected) {
                throw "Unexpected result from the C program for ${fixture} with $chosen (exit $($result.Code)): $($result.Out)$($result.Err)"
            }
            if ($expectedCode -eq 1) {
                $line = Get-Content -LiteralPath "$stem.err" -Encoding utf8 -TotalCount 1
                if (($result.Err -split "`r?`n") -cnotcontains $line) { throw "Expected '$line' on stderr for $fixture with $chosen" }
            }
        }
    }
    $env:PATH = $originalPath
    $semantics = Join-Path $work 'behavior.md'
    $lines = Get-Content -LiteralPath "$root\docs\semantics.md" -Encoding utf8
    $start = [Array]::IndexOf($lines, '````algodown') + 1
    $end = [Array]::IndexOf($lines, '````', $start)
    [IO.File]::WriteAllText($semantics, (($lines[$start..($end - 1)]) -join "`n") + "`n")
    Invoke-Checked $exe @('test', $semantics, '--target', 'c', '-o', (Join-Path $work 'semantics'))
    Remove-Item Env:ALGODOWN_PACK_DIR -ErrorAction SilentlyContinue

    # Every generator builds with MSVC's warnings as errors, loads as a DLL and emits a program.
    $targets = Get-Content -LiteralPath "$root\algodown\built-targets.txt"
    & "$root\algodown\build.ps1" -Component generators -Destination $packDir -Compiler $Compiler -Targets $targets
    $env:ALGODOWN_PACK_DIR = $packDir
    $dxc = Get-ChildItem -Path "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\$($env:PROCESSOR_ARCHITECTURE.ToLowerInvariant() -replace 'amd64', 'x64')\dxc.exe" -ErrorAction SilentlyContinue |
        Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName
    if (-not $dxc) { throw 'dxc was not found in the Windows SDK.' }
    $env:PATH = $noTools
    foreach ($target in $targets) {
        $emitted = Join-Path $work "emitted $target"
        if ($target -eq 'asm') {
            # The asm target writes assembly for the machine the generator was built for: armasm64's dialect on
            # arm64 and MASM on x64. Both link against the C library alone.
            Invoke-Checked $exe @('build', "$root\algodown\tests\gpu.md", '--target', 'asm', '-o', $emitted)
            $env:PATH = $originalPath
            Push-Location -LiteralPath $emitted
            if ((Get-Content -LiteralPath 'gpu.asm' -TotalCount 1) -match 'x86-64') {
                Invoke-Checked 'ml64.exe' @('/nologo', '/c', 'gpu.asm')
            } else {
                Invoke-Checked 'armasm64.exe' @('-nologo', 'gpu.asm', 'gpu.obj')
            }
            Invoke-Checked 'link.exe' @('/nologo', 'gpu.obj', '/out:gpu.exe')
            $actual = (Invoke-Checked '.\gpu.exe' @()) -join "`n"
            Pop-Location
            $expected = (Get-Content -LiteralPath "$root\algodown\tests\gpu.txt") -join "`n"
            if ($actual -cne $expected) { throw "Unexpected output from the asm program: $actual" }
            $env:PATH = $noTools
            continue
        }
        Invoke-Checked $exe @('build', "$root\algodown\tests\gpu.md", '--target', $target, '-o', $emitted)
        if (-not (Get-ChildItem -LiteralPath $emitted -File)) { throw "The $target generator wrote nothing." }
        if ($target -eq 'hlsl' -and $dxc) {
            # The Windows SDK's dxc: the check shader, then the library with every function exported, which
            # generates and validates DXIL for each function.
            Push-Location -LiteralPath $emitted
            Invoke-Checked $dxc @('-nologo', '-T', 'cs_6_0', '-E', 'main', 'gpu.hlsl', '-Fo', 'gpu.dxil')
            Invoke-Checked $dxc @('-nologo', '-T', 'lib_6_3', '-default-linkage', 'external', 'gpu.hlsli', '-Fo', 'gpu.lib.dxil')
            Pop-Location
        }
    }
    $env:PATH = $originalPath

    # The C++ backend's programs for the same fixtures, compiled with cl.exe (`algodown run --target cpp` looks for a
    # GCC-style compiler): MSVC evaluates call arguments right to left, so these check the backend's ordering.
    foreach ($fixture in $fixtures) {
        $stem = $fixture -replace '\.md$', ''
        $emitted = Join-Path $work "cpp $([IO.Path]::GetFileName($stem))"
        Invoke-Checked $exe @('build', $fixture, '--profile', 'exact', '--target', 'cpp', '-o', $emitted)
        Push-Location -LiteralPath $emitted
        $sources = @(Get-ChildItem -LiteralPath $emitted -Filter '*.cpp' | ForEach-Object Name)
        Invoke-Checked $Compiler (@('/nologo', '/std:c++20', '/EHsc', '/O1', '/fp:precise', '/utf-8', '/bigobj', '/w',
            '/Fe:program.exe') + $sources)
        Pop-Location
        $programArguments = if (Test-Path -LiteralPath "$stem.args") { @(Get-Content -LiteralPath "$stem.args" -Encoding utf8) } else { @() }
        $inputPath = if (Test-Path -LiteralPath "$stem.in") { "$stem.in" } else { $null }
        $result = Invoke-Program (Join-Path $emitted 'program.exe') $programArguments $inputPath
        $expected = [IO.File]::ReadAllText("$stem.txt")
        $expectedCode = if (Test-Path -LiteralPath "$stem.err") { 1 } else { 0 }
        if ($result.Code -ne $expectedCode -or $result.Out -cne $expected) {
            throw "Unexpected result from the C++ program for ${fixture} (exit $($result.Code)): $($result.Out)$($result.Err)"
        }
        if ($expectedCode -eq 1) {
            $line = Get-Content -LiteralPath "$stem.err" -Encoding utf8 -TotalCount 1
            if (($result.Err -split "`r?`n") -cnotcontains $line) { throw "Expected '$line' on stderr for $fixture (C++)" }
        }
    }
    # Where there is a GCC-style C++ compiler, it must read arguments, input and files the same way.
    if ('c++', 'g++', 'clang++' | Where-Object { Get-Command "$_.exe" -CommandType Application -ErrorAction SilentlyContinue }) {
        $stem = "$root\algodown\conformance\input_output"
        $programArguments = @('run', "$stem.md", '--target', 'cpp', '-o', (Join-Path $work 'run cpp'), '--') +
            @(Get-Content -LiteralPath "$stem.args" -Encoding utf8)
        $result = Invoke-Program $exe $programArguments "$stem.in"
        if ($result.Code -ne 1 -or $result.Out -cne [IO.File]::ReadAllText("$stem.txt")) {
            throw "Unexpected result from the C++ program built by algodown run (exit $($result.Code)): $($result.Out)$($result.Err)"
        }
    }
    # Source 0.2, as at the end of conformance.sh. The script is in Python.
    $python = 'python', 'python3' | ForEach-Object { Get-Command "$_.exe" -CommandType Application -ErrorAction SilentlyContinue } |
        Where-Object { & $_.Source -c 'import sys; sys.exit(sys.version_info < (3, 9))'; $LASTEXITCODE -eq 0 } |
        Select-Object -First 1 -ExpandProperty Source
    if ($python) {
        $modern = @('c', 'python', 'powershell')
        if (Get-Command 'node.exe' -CommandType Application -ErrorAction SilentlyContinue) { $modern += 'javascript' }
        $env:ALGODOWN_COMPILER = $exe
        Invoke-Checked $python (@('-B', "$root\algodown\tests\v02.py") + $modern)
    } else {
        Write-Output 'Skipped the source 0.2 checks: they need Python 3.9 or later.'
    }
    Remove-Item Env:ALGODOWN_PACK_DIR -ErrorAction SilentlyContinue
    Write-Output "Native Windows build, check, C and C++ fixtures and $($targets.Count) generators passed."
}
finally {
    $env:PATH = $originalPath
    $env:ALGODOWN_PACK_DIR = $originalPackDir
    $env:ALGODOWN_COMPILER = $originalCompiler
    Pop-Location
    # A program that has just exited can stay locked for a moment (an antivirus scan, or x64 emulation on arm64).
    for ($attempt = 1; ; ++$attempt) {
        try {
            Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction Stop
            break
        }
        catch {
            if ($attempt -ge 10) { throw }
            Start-Sleep -Milliseconds 500
        }
    }
}
