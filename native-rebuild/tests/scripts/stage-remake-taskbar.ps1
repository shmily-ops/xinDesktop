[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Bin,
    [switch]$PassThru
)
$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
$pinned = Join-Path $source 'vendor\taskbar-runtime\2026.1'
$destination = Join-Path ([IO.Path]::GetFullPath($Bin)) 'taskbar-runtime'
$manifestHash = 'A9CF73447BEF26A47B78A52425F7DDA6F532210A735461CBB2795D9842D580D2'
$payload = @(
    'LICENSE.md', 'NOTICE.md', 'SOURCE.md', 'lume-taskbar-core.patch', 'settings.json', 'SHA256SUMS.txt',
    'MSVC-RUNTIME-LICENSE.docx', 'MSVC-RUNTIME-SOURCES.md', 'MSVC-RUNTIME-DEPENDENCIES.json',
    'FRAMEWORKS-SOURCES.md', 'WINUI-LICENSE.txt'
)
foreach ($architecture in @('x64', 'arm64')) {
    foreach ($name in @('LumeTaskbarCore.exe', 'ExplorerHooks.dll', 'ExplorerTAP.dll', 'ProgramLog.dll',
        'Xaml.dll', 'resources.pri', 'Assets/SplashScreen.jpeg', 'Assets/SplashScreen.scale-400.jpeg',
        'msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vcruntime140.dll',
        'frameworks/VCLibs.appx', 'frameworks/Microsoft.UI.Xaml.2.8.appx')) {
        $payload += "$architecture/$name"
    }
}
$payload += 'x64/vcruntime140_1.dll'

function Assert-TaskbarFile {
    param([string]$Root, [string]$Relative)
    $itemPath = $Root
    foreach ($part in ($Relative -split '/')) {
        $itemPath = Join-Path $itemPath $part
        $item = Get-Item -LiteralPath $itemPath -Force
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Taskbar payload must not contain reparse points: $itemPath"
        }
    }
    if (-not (Test-Path -LiteralPath $itemPath -PathType Leaf)) {
        throw "Missing taskbar payload file: $itemPath"
    }
    $itemPath
}

$hashes = @{}
$manifest = Assert-TaskbarFile $pinned 'SHA256SUMS.txt'
if ((Get-FileHash -LiteralPath $manifest -Algorithm SHA256).Hash -ne $manifestHash) {
    throw 'The taskbar payload manifest differs from the pinned runtime.'
}
foreach ($line in (Get-Content -LiteralPath $manifest)) {
    if ($line -notmatch '^([A-F0-9]{64}) \*([A-Za-z0-9_./-]+)$') {
        throw 'Invalid taskbar manifest entry.'
    }
    $relative = $Matches[2]
    if ($payload -notcontains $relative -or $hashes.ContainsKey($relative)) {
        throw "Unexpected or duplicate taskbar manifest entry: $relative"
    }
    $hashes[$relative] = $Matches[1]
}
$hashes['SHA256SUMS.txt'] = $manifestHash
if ($hashes.Count -ne $payload.Count) { throw 'The taskbar manifest does not cover the complete payload.' }
foreach ($relative in $payload) {
    $file = Assert-TaskbarFile $pinned $relative
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $hashes[$relative]) {
        throw "Taskbar payload hash mismatch: $relative"
    }
}

# This verifier reads PE headers, imports and exports. It never starts or loads the taskbar core.
$verification = Join-Path $source 'vendor\taskbar-runtime\verify-dependencies.mjs'
$reportText = & node $verification $pinned
if ($LASTEXITCODE -ne 0) { throw 'Pinned taskbar architecture or app-local dependency validation failed.' }
$report = ($reportText -join "`n") | ConvertFrom-Json
if (-not $report.passed) { throw 'Pinned taskbar static validation failed.' }
if (Test-Path -LiteralPath $destination) {
    $directory = Get-Item -LiteralPath $destination -Force
    if (-not $directory.PSIsContainer -or ($directory.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Invalid taskbar staging directory: $destination"
    }
}
& cmake "-DTASKBAR_SOURCE=$pinned" "-DTASKBAR_DESTINATION=$destination" -P (Join-Path $source 'cmake\StageTaskbar.cmake')
if ($LASTEXITCODE -ne 0) { throw 'Taskbar payload staging failed.' }
$staged = @(Get-ChildItem -LiteralPath $destination -Recurse -Force -File)
if ($staged.Count -ne $payload.Count) { throw 'The staged taskbar directory contains unexpected files.' }
foreach ($relative in $payload) {
    $file = Assert-TaskbarFile $destination $relative
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $hashes[$relative]) {
        throw "Staged taskbar payload differs from the pinned runtime: $relative"
    }
}
$result = [pscustomobject]@{
    source = $pinned
    destination = $destination
    staticValidation = $report
    payloadFiles = @($payload | ForEach-Object { 'taskbar-runtime\' + $_.Replace('/', '\') })
    filesSHA256 = $hashes
}
$result | ConvertTo-Json -Depth 12 |
    Set-Content -LiteralPath (Join-Path ([IO.Path]::GetFullPath($Bin)) 'taskbar-payload-verification.json') -Encoding utf8
if ($PassThru) { $result } else { Write-Host "Staged $($payload.Count) verified taskbar payload files." }
