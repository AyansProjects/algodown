# Builds the Windows release archives from an MSVC developer shell, as algodown/package.sh does on Linux and macOS:
# the compiler alone, one archive per generator, everything together, sbom.spdx.json and SHA256SUMS.
param(
    [switch]$Development,
    [Parameter(Mandatory = $true)]
    [string]$Version,
    [Parameter(Mandatory = $true)]
    [string]$Destination,
    [string]$Compiler = 'cl.exe'
)

$ErrorActionPreference = 'Stop'
if ($Version -cnotmatch '^v[0-9][A-Za-z0-9.-]*$') {
    throw 'Usage: algodown\package.ps1 [-Development] -Version vVERSION -Destination DIRECTORY'
}
$root = Split-Path -Parent $PSScriptRoot
$destinationPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)
if (Test-Path -LiteralPath $destinationPath) { throw "Destination already exists: $destinationPath" }

$sbom = Join-Path $root 'algodown\sbom.spdx.json'
if (-not $Development -and -not (Select-String -LiteralPath $sbom -SimpleMatch "`"versionInfo`": `"$($Version.Substring(1))`"" -Quiet)) {
    throw "algodown\sbom.spdx.json describes another version than $Version"
}
$arch = switch ($env:VSCMD_ARG_TGT_ARCH) {
    'arm64' { 'arm64' }
    'x64' { 'x64' }
    default { throw 'Run this from a Visual Studio developer shell for x64 or arm64.' }
}
$name = "algodown-$Version-windows-$arch"
if ($Development) { $name = "$name-development" }

$parent = Split-Path -Parent $destinationPath
New-Item -ItemType Directory -Force -Path $parent | Out-Null
$workspace = Join-Path $parent ('.algodown-package-' + [Guid]::NewGuid().ToString('N'))
$payload = Join-Path $workspace 'payload'
$assets = Join-Path $workspace 'assets'
New-Item -ItemType Directory -Path $payload, $assets, (Join-Path $payload 'packs') | Out-Null

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

# A zip whose entries use '/'. Every file gets the same time first, so the same files give the same archive.
function New-Zip([string]$Path, [string[]]$Entries) {
    $zip = [System.IO.Compression.ZipFile]::Open($Path, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($entry in $Entries) {
            $source = Join-Path $payload ($entry -replace '/', '\')
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $zip, $source, $entry, [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    }
    finally {
        $zip.Dispose()
    }
}

try {
    $targets = Get-Content -LiteralPath (Join-Path $root 'algodown\built-targets.txt')
    & (Join-Path $root 'algodown\build.ps1') -Component compiler -Destination $payload -Compiler $Compiler
    & (Join-Path $root 'algodown\build.ps1') -Component generators -Destination (Join-Path $payload 'packs') `
        -Compiler $Compiler -Targets $targets
    if (-not $Development) {
        $previous = $env:ALGODOWN_PACK_DIR
        $env:ALGODOWN_PACK_DIR = Join-Path $payload 'packs'
        & (Join-Path $payload 'algodown.exe') targets --require-installed
        $status = $LASTEXITCODE
        $env:ALGODOWN_PACK_DIR = $previous
        if ($status -ne 0) { throw 'Every generator must be installed in a release archive.' }
        if ((& (Join-Path $payload 'algodown.exe') --version) -cne "algodown $($Version.Substring(1))") {
            throw "MD_COMPILER_VERSION in algodown\core\source_version.h is another version than $Version"
        }
    }
    Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $payload 'LICENSE')
    # The compiler and the packs hold code ported from other projects; their notices ship in every archive.
    Copy-Item -LiteralPath (Join-Path $root 'THIRD_PARTY_NOTICES.md') `
        -Destination (Join-Path $payload 'THIRD_PARTY_NOTICES.md')
    foreach ($page in 'README.md', 'CHANGELOG.md') {
        Copy-Item -LiteralPath (Join-Path $root $page) -Destination (Join-Path $payload $page)
    }
    $stamp = [datetime]::new(2026, 1, 1)
    Get-ChildItem -LiteralPath $payload -Recurse -File | ForEach-Object { $_.LastWriteTime = $stamp }

    $notices = @('LICENSE', 'THIRD_PARTY_NOTICES.md')
    $pages = @('README.md', 'CHANGELOG.md')
    $commands = @('algodown.exe')
    New-Zip (Join-Path $assets "$name-core.zip") ($commands + $notices + $pages)
    foreach ($target in $targets) {
        New-Zip (Join-Path $assets "$name-generator-$target.zip") ($notices + @("packs/algodown-$target.dll"))
    }
    $everything = $commands + $notices + $pages + ($targets | ForEach-Object { "packs/algodown-$_.dll" })
    New-Zip (Join-Path $assets "$name-all.zip") $everything

    # The same format as sha256sum, so `sha256sum -c SHA256SUMS` checks it on any system.
    Copy-Item -LiteralPath $sbom -Destination (Join-Path $assets 'sbom.spdx.json')
    $sums = Get-ChildItem -LiteralPath $assets -File | Sort-Object Name | ForEach-Object {
        '{0}  ./{1}' -f (Get-FileHash -Algorithm SHA256 -LiteralPath $_.FullName).Hash.ToLowerInvariant(), $_.Name
    }
    [System.IO.File]::WriteAllText((Join-Path $assets 'SHA256SUMS'), ($sums -join "`n") + "`n")

    # Only the invocation that creates the destination may install artifacts there.
    New-Item -ItemType Directory -Path $destinationPath | Out-Null
    Get-ChildItem -LiteralPath $assets | Move-Item -Destination $destinationPath
    Write-Output "Wrote $destinationPath"
}
finally {
    Remove-Item -LiteralPath $workspace -Recurse -Force -ErrorAction SilentlyContinue
}
