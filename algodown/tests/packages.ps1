# Tests the Windows release archives outside the checkout, as algodown/tests/packages.sh does on Linux and macOS:
# checksums, a compiler-only install, a compiler with one generator, and the full bundle.
# Run from an MSVC developer shell: pwsh -File algodown\tests\packages.ps1 [ASSET_DIRECTORY]
param([string]$Assets = '', [string]$Compiler = 'cl.exe')

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$work = Join-Path ([IO.Path]::GetTempPath()) "algodown packages $([Guid]::NewGuid())"
$originalPackDir = $env:ALGODOWN_PACK_DIR
$originalExternalPackDir = $env:ALGODOWN_EXTERNAL_PACK_DIR
New-Item -ItemType Directory -Path $work | Out-Null

function Invoke-Checked {
    param([string]$Tool, [string[]]$ToolArguments)
    & $Tool @ToolArguments
    if ($LASTEXITCODE -ne 0) { throw "$Tool failed with exit code $LASTEXITCODE" }
}

function Expand-Into([string]$Archive, [string]$Directory) {
    New-Item -ItemType Directory -Force -Path $Directory | Out-Null
    Expand-Archive -LiteralPath $Archive -DestinationPath $Directory -Force
}

try {
    if (-not $Assets) {
        $Assets = Join-Path $work 'assets'
        & (Join-Path $root 'algodown\package.ps1') -Development -Version v0.0.0-test -Destination $Assets -Compiler $Compiler
    }
    $Assets = (Resolve-Path -LiteralPath $Assets).Path

    foreach ($line in Get-Content -LiteralPath (Join-Path $Assets 'SHA256SUMS')) {
        $hash, $file = $line -split '  \./', 2
        $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $Assets $file)).Hash.ToLowerInvariant()
        if ($actual -cne $hash) { throw "Checksum mismatch for $file" }
    }
    $core = Get-ChildItem -LiteralPath $Assets -Filter 'algodown-*-core.zip' | Select-Object -ExpandProperty FullName
    $c = Get-ChildItem -LiteralPath $Assets -Filter 'algodown-*-generator-c.zip' | Select-Object -ExpandProperty FullName
    $all = Get-ChildItem -LiteralPath $Assets -Filter 'algodown-*-all.zip' | Select-Object -ExpandProperty FullName
    if (@($core).Count -ne 1 -or @($c).Count -ne 1 -or @($all).Count -ne 1) { throw 'Expected one core, C and bundle archive.' }

    $spec = Join-Path $work 'hello.md'
    Copy-Item -LiteralPath "$root\docs\examples\01_hello_world.md" -Destination $spec
    Remove-Item Env:ALGODOWN_PACK_DIR -ErrorAction SilentlyContinue
    Remove-Item Env:ALGODOWN_EXTERNAL_PACK_DIR -ErrorAction SilentlyContinue

    # The compiler alone checks a spec, and says a generator is missing.
    $coreOnly = Join-Path $work 'core only'
    Expand-Into $core $coreOnly
    Invoke-Checked "$coreOnly\algodown.exe" @('check', $spec)
    $ErrorActionPreference = 'Continue'
    $log = & "$coreOnly\algodown.exe" build $spec --target c -o (Join-Path $work 'nothing') 2>&1 | Out-String
    $status = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    if ($status -eq 0 -or $log -notmatch "generator 'c' is not installed") { throw "Expected a missing-generator error: $log" }

    # The compiler with the C generator builds a program that runs.
    $selected = Join-Path $work 'selected'
    Expand-Into $core $selected
    Expand-Into $c $selected
    $generated = Join-Path $work 'generated'
    Invoke-Checked "$selected\algodown.exe" @('build', $spec, '--target', 'c', '-o', $generated)
    # The command uses the packs beside it.
    $output = Invoke-Checked "$selected\algodown.exe" @('run', $spec, '--target', 'c', '-o', (Join-Path $work 'run hello'))
    if (($output -join "`n") -cnotmatch '(^|\n)Hello, world!$') { throw "Unexpected output from algodown: $output" }
    # So does a link to it in another folder, which is how WinGet starts a program. Making one needs Developer Mode or
    # an administrator.
    $link = Join-Path $work 'links é\algodown.exe'
    New-Item -ItemType Directory -Path (Split-Path $link) | Out-Null
    try { New-Item -ItemType SymbolicLink -Path $link -Target "$selected\algodown.exe" -ErrorAction Stop | Out-Null }
    catch { Write-Warning "Skipped the link check: $_"; $link = $null }
    if ($link) {
        $output = Invoke-Checked $link @('run', $spec, '--target', 'c', '-o', (Join-Path $work 'run link'))
        if (($output -join "`n") -cnotmatch '(^|\n)Hello, world!$') { throw "Unexpected output through a link: $output" }
    }
    Push-Location -LiteralPath $generated
    try {
        $flags = @('/nologo', '/std:c11', '/utf-8', '/MT', '/D_CRT_SECURE_NO_WARNINGS', '/Fe:hello.exe')
        if (Test-Path -LiteralPath 'mdc.c') {
            Invoke-Checked $Compiler ($flags + @('/w', 'hello_world.c', 'mdc.c'))
        }
        else {
            Invoke-Checked $Compiler ($flags + @('/W4', '/WX', 'hello_world.c'))
        }
        $actual = Invoke-Checked '.\hello.exe' @()
    }
    finally {
        Pop-Location
    }
    if ($actual -cne 'Hello, world!') { throw "Unexpected output from the selected-pack install: $actual" }

    # The bundle has every generator, and each emits a program.
    $bundle = Join-Path $work 'all'
    Expand-Into $all $bundle
    foreach ($page in 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'CHANGELOG.md', 'README.md') {
        if ((Get-FileHash -LiteralPath "$root\$page").Hash -ne (Get-FileHash -LiteralPath "$bundle\$page").Hash) {
            throw "The bundle's $page differs."
        }
    }
    # The bundle holds the compiler, every pack and those four pages, and nothing else.
    $expected = @('algodown.exe', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'CHANGELOG.md', 'README.md') +
        (Get-Content -LiteralPath "$root\algodown\built-targets.txt" | ForEach-Object { "packs\algodown-$_.dll" })
    $actual = Get-ChildItem -LiteralPath $bundle -Recurse -File | ForEach-Object { $_.FullName.Substring($bundle.Length + 1) }
    if (Compare-Object $expected $actual) { throw 'The bundle holds other files than it should.' }
    if (-not (Select-String -LiteralPath (Join-Path $Assets 'SHA256SUMS') -SimpleMatch ' ./sbom.spdx.json' -Quiet)) {
        throw 'SHA256SUMS omits sbom.spdx.json.'
    }
    Invoke-Checked "$bundle\algodown.exe" @('targets', '--require-installed')
    foreach ($target in Get-Content -LiteralPath "$root\algodown\built-targets.txt") {
        Invoke-Checked "$bundle\algodown.exe" @('build', "$root\algodown\tests\gpu.md", '--target', $target, '-o',
            (Join-Path $work "bundle $target"))
    }
    Write-Output 'Windows compiler-only, selected-pack, and full-bundle installs passed.'
}
finally {
    $env:ALGODOWN_PACK_DIR = $originalPackDir
    $env:ALGODOWN_EXTERNAL_PACK_DIR = $originalExternalPackDir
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
