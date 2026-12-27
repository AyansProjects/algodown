param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('compiler', 'generators', 'headers')]
    [string]$Component,
    [Parameter(Mandatory = $true)]
    [string]$Destination,
    [string[]]$Targets = @(),
    [string]$Compiler = 'cl.exe'
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$destinationPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)
$supportedTargets = Get-Content -LiteralPath (Join-Path $root 'built-targets.txt')
if ($Component -ne 'generators' -and $Targets.Count -ne 0) {
    throw "The $Component build takes no generator names."
}
if ($Component -eq 'generators') {
    if ($Targets.Count -eq 0) { throw 'Select at least one generator.' }
    foreach ($target in $Targets) {
        if ($target -cnotin $supportedTargets) { throw "No native generator source for $target." }
    }
}

$scratch = Join-Path $destinationPath ('.mdcode-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $scratch | Out-Null
# /Brepro: the same sources give the same bytes, with no build time in the files.
$flags = @('/nologo', '/std:c11', '/utf-8', '/W4', '/WX', '/MT', '/Brepro', '/D_CRT_SECURE_NO_WARNINGS')
# MDCODE_SANITIZE=address builds the compiler and packs with AddressSanitizer and debug info, like build.sh.
# MSVC has no other sanitizer, so any other name is refused rather than ignored.
if ($env:MDCODE_SANITIZE) {
    foreach ($name in ($env:MDCODE_SANITIZE -split ',')) {
        if ($name -ne 'address') { throw "MSVC supports only MDCODE_SANITIZE=address, not '$name'." }
    }
    $flags += @('/fsanitize=address', '/Zi')
}

function Invoke-Compiler([string[]]$CompilerArguments) {
    & $Compiler @flags @CompilerArguments
    if ($LASTEXITCODE -ne 0) { throw "C compiler failed with exit code $LASTEXITCODE." }
}

# Write-Headers DIRECTORY: the compiler's generated headers (embedded runtime specs and the standard library).
# The headers component writes them alone, for builds of the core outside this script (the parser fuzzers).
function Write-Headers([string]$Directory) {
    & "$scratch\embed.exe" md_import_numeric_source "$root\core\runtime\import_numeric.mdcode" |
        Set-Content -LiteralPath "$Directory\source.h" -Encoding Ascii
    if ($LASTEXITCODE -ne 0) { throw "Could not embed numeric import helpers." }
    & "$scratch\embed.exe" md_import_format_source "$root\core\runtime\import_format.mdcode" |
        Add-Content -LiteralPath "$Directory\source.h" -Encoding Ascii
    if ($LASTEXITCODE -ne 0) { throw "Could not embed formatting import helpers." }
    & "$scratch\embed.exe" md_import_notation_source "$root\core\runtime\import_notation.mdcode" |
        Add-Content -LiteralPath "$Directory\source.h" -Encoding Ascii
    if ($LASTEXITCODE -ne 0) { throw "Could not embed notation import helpers." }
    & "$scratch\embed.exe" md_import_time_source "$root\core\runtime\import_time.mdcode" |
        Add-Content -LiteralPath "$Directory\source.h" -Encoding Ascii
    if ($LASTEXITCODE -ne 0) { throw "Could not embed date and time import helpers." }
    & "$scratch\embed.exe" md_import_list_source "$root\core\runtime\import_list.mdcode" |
        Add-Content -LiteralPath "$Directory\source.h" -Encoding Ascii
    if ($LASTEXITCODE -ne 0) { throw "Could not embed list import helpers." }
    & "$scratch\embed.exe" md_optional_source "$root\core\runtime\optional.mdcode" |
        Set-Content -LiteralPath "$Directory\value_source.h" -Encoding Ascii
    if ($LASTEXITCODE -ne 0) { throw "Could not embed optional value helpers." }
    & "$scratch\embed.exe" md_tensor_source "$root\core\runtime\tensors.md" |
        Set-Content -LiteralPath "$Directory\tensor_source.h" -Encoding Ascii
    if ($LASTEXITCODE -ne 0) { throw "Could not embed tensor loops." }
    & "$scratch\embed.exe" md_tuple_source "$root\core\runtime\tuple.mdcode" |
        Add-Content -LiteralPath "$Directory\value_source.h" -Encoding Ascii
    if ($LASTEXITCODE -ne 0) { throw "Could not embed tuple value helpers." }
    # The standard library: each stdlib\<name>.md, and the table stdlib.c reads them from (sorted by name).
    Set-Content -LiteralPath "$Directory\stdlib_source.h" -Value '' -Encoding Ascii
    $table = 'static const struct { const char *name; const char *text; } md_stdlib_modules[] = {'
    foreach ($module in (Get-ChildItem -LiteralPath "$root\stdlib" -Filter '*.md' | Sort-Object Name)) {
        $stem = $module.BaseName
        & "$scratch\embed.exe" "md_stdlib_$stem" $module.FullName |
            Add-Content -LiteralPath "$Directory\stdlib_source.h" -Encoding Ascii
        if ($LASTEXITCODE -ne 0) { throw "Could not embed the $stem standard library module." }
        $table += " {`"$stem`", md_stdlib_$stem},"
    }
    Add-Content -LiteralPath "$Directory\stdlib_source.h" -Value "$table`n};" -Encoding Ascii
}

Push-Location $scratch
try {
    if ($Component -eq 'headers') {
        Invoke-Compiler @('/Fe:embed.exe', "$root\core\embed.c")
        New-Item -ItemType Directory -Force -Path $destinationPath | Out-Null
        Write-Headers $destinationPath
    } elseif ($Component -eq 'compiler') {
        Invoke-Compiler @('/Fe:embed.exe', "$root\core\embed.c")
        Write-Headers $scratch
        Invoke-Compiler @('/Fe:algodown.exe', "/I$scratch", "$root\core\algodown.c", "$root\core\frontend.c", "$root\core\host.c",
            "$root\core\import_python.c", "$root\core\import_python_integer.c", "$root\core\import_python_catalog.c",
            "$root\core\import_python_format.c",
            "$root\core\pyparse.c", "$root\core\pyunparse.c",
            "$root\core\pyunicode.c", "$root\core\util.c",
            "$root\core\driver.c", "$root\core\data.c", "$root\core\deploy.c", "$root\core\spec.c", "$root\core\markdown.c", "$root\core\errors.c",
            "$root\core\check.c", "$root\core\tensor.c", "$root\core\check_stmt.c", "$root\core\check_expr.c", "$root\core\stdlib.c",
            "$root\core\english.c", "$root\core\mathtex.c", "$root\core\ir.c", "$root\core\kit.c",
            # The parsers recurse: the 8 MB stack Linux and macOS give a program, not the 1 MB default here.
            '/link', '/STACK:8388608', '/Brepro')
        Move-Item -LiteralPath (Join-Path $scratch 'algodown.exe') -Destination $destinationPath -Force
        # mdcode, mdc and md are the same command. They are copies, because links need extra rights on Windows.
        foreach ($name in 'mdcode.exe', 'mdc.exe', 'md.exe') {
            Copy-Item -LiteralPath (Join-Path $destinationPath 'algodown.exe') `
                -Destination (Join-Path $destinationPath $name) -Force
        }
    } else {
        # Each supported language lives in languages\<id>\: generator.c (programs of scalars), backend.c (the whole
        # language) and runtime\, the files its programs use, embedded in the pack.
        Invoke-Compiler @('/Fe:embed.exe', "$root\core\embed.c")
        foreach ($target in $Targets) {
            $source = Join-Path $root "languages\$target\generator.c"
            $name = "algodown-$target.dll"
            $backend = Join-Path $root "languages\$target\backend.c"
            if (-not (Test-Path -LiteralPath $backend)) {
                Invoke-Compiler (@('/LD', "/Fe:$name") + @($source, '/link', '/Brepro'))
            } else {
                # The scalar generator and the backend are compiled apart (each embeds its own files) and linked
                # as one pack.
                $files = "$scratch\runtime_files.h"
                Set-Content -LiteralPath $files -Value '' -Encoding Ascii
                $table = 'static const BkRuntimeFile md_runtime_files[] = {'
                $count = 0
                # A pack that writes its program through another pack embeds that pack's runtime: Assembly,
                # GLSL and HLSL build C.
                $from = if ($target -in @('asm', 'glsl', 'hlsl')) { 'c' } else { $target }
                $runtimeDir = Join-Path $root "languages\$from\runtime"
                if (Test-Path -LiteralPath $runtimeDir) {
                    $runtimeFiles = Get-ChildItem -LiteralPath $runtimeDir -File -Recurse |
                        ForEach-Object { $_.FullName.Substring($runtimeDir.Length + 1).Replace('\', '/') } |
                        Sort-Object -CaseSensitive
                    foreach ($file in $runtimeFiles) {
                        & "$scratch\embed.exe" "md_runtime_$count" (Join-Path $runtimeDir $file) |
                            Add-Content -LiteralPath $files -Encoding Ascii
                        if ($LASTEXITCODE -ne 0) { throw "Could not embed $file." }
                        $table += " {`"$file`", md_runtime_$count, sizeof md_runtime_$count - 1},"
                        $count += 1
                    }
                }
                Add-Content -LiteralPath $files -Value "$table {0, 0, 0}};`n#define MD_RUNTIME_FILE_COUNT $count" `
                    -Encoding Ascii
                Invoke-Compiler (@('/c', "/I$scratch", '/Fo:generator.obj') + @($source))
                $parts = @($backend, "$root\core\backend.c", "$root\core\kit.c", "$root\core\ir.c",
                    "$root\core\util.c", "$root\core\pyunparse.c", "$root\core\pyunicode.c", "$root\core\dynamic.c")
                $objects = @('generator.obj')
                for ($i = 0; $i -lt $parts.Count; $i++) {
                    Invoke-Compiler @('/c', "/I$scratch", "/Fo:backend$i.obj", $parts[$i])
                    $objects += "backend$i.obj"
                }
                Invoke-Compiler (@('/LD', "/Fe:$name") + $objects + @('/link', '/Brepro'))
                Remove-Item -LiteralPath ($objects | ForEach-Object { Join-Path $scratch $_ })
            }
            Move-Item -LiteralPath (Join-Path $scratch $name) -Destination $destinationPath -Force
        }
    }
}
finally {
    Pop-Location
    Remove-Item -LiteralPath $scratch -Recurse -Force
}
