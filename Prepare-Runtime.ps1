#requires -Version 5.1
<#
.SYNOPSIS
Prepare the eight external files for a local Lume 1.2.0 build before running CMake.
.DESCRIPTION
Use either the original 1.2.0 installer or an installed/extracted application
directory (the directory containing wallpaper-runtime and ui). No installation,
network access, or import of Lume executables, plugins or user data is needed.
Only use files you are entitled to use. These files are not part of the source
license. Keep them out of source archives and review terms before redistribution.
.EXAMPLE
.\Prepare-Runtime.ps1 -Installer 'C:\Downloads\LumeSetup-1.2.0.exe'
.EXAMPLE
.\Prepare-Runtime.ps1 -Installer '.\LumeSetup-1.2.0.exe' -InnoUnp 'C:\Tools\innounp.exe'
.EXAMPLE
.\Prepare-Runtime.ps1 -AppDir 'D:\Lume'
#>
[CmdletBinding(DefaultParameterSetName = 'Installer')]
param(
    [Parameter(Mandatory, ParameterSetName = 'Installer')]
    [ValidateNotNullOrEmpty()][string]$Installer,
    [Parameter(ParameterSetName = 'Installer')]
    [string]$InnoUnp = $env:LUME_INNOUNP,
    [Parameter(Mandatory, ParameterSetName = 'AppDir')]
    [ValidateNotNullOrEmpty()][string]$AppDir
)
$ErrorActionPreference = 'Stop'
$installerHash = 'F63086652577BCDF66497C3D02F87988A21E6A80CDE4020BD775ED3149B879CF'
$files = [ordered]@{
    'wallpaper-runtime\mpv.exe' = '3BA74E88277E76E830967BEA421E63492A43603F6950858B1217CC57C2D1A4E5'
    'wallpaper-runtime\d3dcompiler_43.dll' = '4B074A3976399DC735484F5D43D04B519B7BDEE8AC719D9AB8ED6BD4E6BE0345'
    'ui\assets\fonts\Allura.otf' = '6010068F94A534FB57E95B7D8200E90694B8600BDFEAD400CB1E795C7DA680B7'
    'ui\assets\fonts\Anurati.otf' = '9B6C41CB089EA9F682F177D2A5DC21E1828C39E6F20B9A4C11D999DE912E00C3'
    'ui\assets\fonts\Futurist Fixed-width.ttf' = 'FA56B33C155DA968B982129F945A985637BBDE3C6A132930D1F2CA21857F902A'
    'ui\assets\fonts\GeosansLight.ttf' = 'EA0832B1A549C82AB2A0945FF456C41D134478A8337E1CF0201806BF84A96F40'
    'ui\assets\fonts\Quicksand.otf' = '2C81DD94EBAB720F768B88DE0E4EC953A5528685B64B1B9A0902835F39FACF83'
    'ui\assets\fonts\Ruthligos.ttf' = '3F080183223F55CC36EAEE935541EFA906386724F8DF69E1A2CEB3FC24F7AD99'
}

function Assert-PinnedFile([string]$Path, [string]$Expected) {
    if (-not [IO.File]::Exists($Path)) { throw "Missing required file: $Path" }
    if ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ne $Expected) {
        throw "SHA-256 mismatch; expected the official Lume 1.2.0 file: $Path"
    }
}

# All destination components are fixed by this script, never by the input.
function Get-OutputDirectory([string]$Relative) {
    $path = $PSScriptRoot
    foreach ($part in $Relative.Split('\')) {
        $path = Join-Path $path $part
        $dir = [IO.Directory]::CreateDirectory($path)
        if ($dir.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Refusing to write through a linked directory: $path"
        }
    }
    return $path
}

if (-not [IO.Directory]::Exists((Join-Path $PSScriptRoot 'native-rebuild'))) {
    throw 'Run Prepare-Runtime.ps1 from the root of the extracted Lume source package.'
}
$fromInstaller = $PSCmdlet.ParameterSetName -eq 'Installer'
if ($fromInstaller) {
    $Installer = (Get-Item -LiteralPath $Installer).FullName
    Assert-PinnedFile $Installer $installerHash
    if (-not $InnoUnp) {
        $tool = Get-Command innounp.exe -CommandType Application -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if (-not $tool) { throw 'Set -InnoUnp to the path of innounp.exe or use -AppDir instead.' }
        $InnoUnp = $tool.Source
    }
    $InnoUnp = (Get-Item -LiteralPath $InnoUnp).FullName
} else {
    $AppDir = (Get-Item -LiteralPath $AppDir).FullName
    if (-not [IO.Directory]::Exists($AppDir)) { throw '-AppDir must be an application directory.' }
}

$build = Get-OutputDirectory 'build-artifacts\native-rebuild'
$player = Get-OutputDirectory 'build-artifacts\native-rebuild\wallpaper-runtime'
$fonts = Get-OutputDirectory 'native-rebuild\ui\assets\fonts'
$scratch = Join-Path $build ('runtime-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $scratch
try {
    if ($fromInstaller) {
        # Flat extraction: only these exact names, never a full application tree.
        $masks = @($files.Keys | ForEach-Object { '{app}\' + $_ })
        & $InnoUnp -e -q -b "-d$scratch" $Installer @masks | Write-Verbose
        if ($LASTEXITCODE -ne 0) { throw "innounp extraction failed (exit $LASTEXITCODE)." }
    }
    $pending = @{}
    foreach ($relative in $files.Keys) {
        $name = [IO.Path]::GetFileName($relative)
        $staged = Join-Path $scratch $name
        if (-not $fromInstaller) {
            [IO.File]::Copy((Join-Path $AppDir $relative), $staged, $false)
        }
        Assert-PinnedFile $staged $files[$relative]
        $destDir = if ($relative.StartsWith('wallpaper-runtime\')) { $player } else { $fonts }
        $target = Join-Path $destDir $name
        if (Test-Path -LiteralPath $target) {
            Assert-PinnedFile $target $files[$relative]
        } else {
            $pending[$staged] = $target
        }
    }
    # All eight inputs and every existing destination have passed verification.
    # Move does not replace a file that appeared during validation.
    foreach ($staged in $pending.Keys) { [IO.File]::Move($staged, $pending[$staged]) }
    Write-Host "Verified 8 Lume 1.2.0 inputs; imported $($pending.Count), already present $(8 - $pending.Count)."
} finally {
    # Delete only our flat, known temporary files. Never recurse or clean an input directory.
    if ([IO.Directory]::Exists($scratch) -and
        -not ([IO.File]::GetAttributes($scratch) -band [IO.FileAttributes]::ReparsePoint)) {
        foreach ($relative in $files.Keys) {
            $path = Join-Path $scratch ([IO.Path]::GetFileName($relative))
            if ([IO.File]::Exists($path)) {
                [IO.File]::SetAttributes($path, [IO.FileAttributes]::Normal)
                [IO.File]::Delete($path)
            }
        }
        if (-not [IO.Directory]::GetFileSystemEntries($scratch).Length) {
            [IO.Directory]::Delete($scratch, $false)
        } else {
            Write-Warning "Unexpected temporary files retained in: $scratch"
        }
    }
}
