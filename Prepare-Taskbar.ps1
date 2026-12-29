#requires -Version 5.1
# Called by Build.ps1. Import the official taskbar runtime, including its
# notices and frameworks, without copying anything else from the app.
[CmdletBinding()]
param(
    [Parameter(Mandatory, ParameterSetName='Installer')][ValidateNotNullOrEmpty()][string]$Installer,
    [Parameter(Mandatory, ParameterSetName='Directory')][ValidateNotNullOrEmpty()][string]$AppDir
)
$ErrorActionPreference = 'Stop'
$installerHash = 'F63086652577BCDF66497C3D02F87988A21E6A80CDE4020BD775ED3149B879CF'
$manifestHash = '3AA5E2424DCFFC831983B5607AC3E066EF78A5061A6DA46AD9BD04CC526F2F34'
function Assert-PinnedFile([string]$Path, [string]$Hash) {
    if (-not [IO.File]::Exists($Path) -or (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ne $Hash) {
        throw "Missing or mismatched Lume 1.2.0 file: $Path"
    }
}

if ($Installer) {
    $Installer = (Get-Item -LiteralPath $Installer).FullName
    Assert-PinnedFile $Installer $installerHash
} else {
    $installed = Join-Path (Get-Item -LiteralPath $AppDir).FullName 'taskbar-runtime'
    Assert-PinnedFile (Join-Path $installed 'SHA256SUMS.txt') $manifestHash
}

$build = $PSScriptRoot
foreach ($name in 'build-artifacts','native-rebuild') {
    $build = Join-Path $build $name
    if ([IO.Directory]::CreateDirectory($build).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Refusing a linked build directory: $build"
    }
}
$output = Join-Path $build 'official-taskbar'
$reuse = Test-Path -LiteralPath $output
if ($reuse) {
    $stage = $output
    if ((Get-Item -LiteralPath $stage).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Refusing a linked taskbar directory: $stage"
    }
} else {
    # Publish only after checking all 38 files. Never replace or remove an existing tree.
    $stage = Join-Path $build ('taskbar-' + [guid]::NewGuid().ToString('N'))
    $null = New-Item -ItemType Directory -Path $stage
    if ($Installer) {
        $tool = if ($env:LUME_INNOUNP) { (Get-Item -LiteralPath $env:LUME_INNOUNP).FullName }
                else { (Get-Command innounp.exe -CommandType Application -ErrorAction Stop).Source }
        # The pinned installer contains exactly 38 files under this prefix.
        & $tool -x -q -b "-d$stage" '-c{app}\taskbar-runtime' $Installer '{app}\taskbar-runtime\*' | Write-Verbose
        if ($LASTEXITCODE) { throw "innounp failed (exit $LASTEXITCODE)." }
    } else {
        [IO.File]::Copy((Join-Path $installed 'SHA256SUMS.txt'), (Join-Path $stage 'SHA256SUMS.txt'))
    }
}

$manifest = Join-Path $stage 'SHA256SUMS.txt'
Assert-PinnedFile $manifest $manifestHash
$hashes = @{}
foreach ($line in Get-Content -LiteralPath $manifest) {
    if ($line -cnotmatch '^([A-F0-9]{64}) \*([A-Za-z0-9_./-]+)$') { throw 'Invalid taskbar manifest.' }
    $relative = $Matches[2]
    if ($relative.Split('/') -contains '..' -or $relative.StartsWith('/') -or $hashes.ContainsKey($relative)) {
        throw 'Unexpected taskbar manifest path.'
    }
    $hashes[$relative] = $Matches[1]
}
if ($hashes.Count -ne 37) { throw 'Unexpected taskbar manifest entries.' }
foreach ($relative in $hashes.Keys) {
    $target = Join-Path $stage $relative
    if ($AppDir) {
        $from = Join-Path $installed $relative
        if ($reuse) { Assert-PinnedFile $from $hashes[$relative] }
        else {
            $null = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
            [IO.File]::Copy($from, $target)
        }
    }
    Assert-PinnedFile $target $hashes[$relative]
}
if (@(Get-ChildItem -LiteralPath $stage -Recurse -Force -File).Count -ne 38) {
    throw "Unexpected files in taskbar staging: $stage"
}
if (-not $reuse) {
    if ([IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($stage)) -ne $build -or
        [IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($output)) -ne $build) {
        throw 'Unexpected taskbar staging paths.'
    }
    [IO.Directory]::Move($stage, $output)
}
Write-Host 'Verified all 38 official Lume 1.2.0 taskbar files.'
