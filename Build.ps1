#requires -Version 7.0
[CmdletBinding(DefaultParameterSetName='Source')]
param(
    [Parameter(Mandatory,ParameterSetName='Installer')][string]$Installer,
    [Parameter(Mandatory,ParameterSetName='Directory')][string]$AppDir,
    [string]$InnoUnp=$env:LUME_INNOUNP,
    [string]$Iscc=$env:LUME_ISCC
)
$ErrorActionPreference='Stop'
$source=Join-Path $PSScriptRoot 'native-rebuild'
foreach ($tool in 'cl.exe','cmake.exe','ninja.exe','node.exe','rc.exe') {
    if (!(Get-Command $tool -CommandType Application -ErrorAction SilentlyContinue)) { throw "Missing $tool. See BUILDING.md and run Build.cmd." }
}
if ($PSCmdlet.ParameterSetName -eq 'Source') {
    Push-Location -LiteralPath $source
    try {
        & cmake --preset settings-shell
        if ($LASTEXITCODE) { throw 'Configuration failed.' }
        & cmake --build --preset settings-shell --target LumeSettingsShell LumeIconHost
        if ($LASTEXITCODE) { throw 'Build failed.' }
    } finally { Pop-Location }
    return
}
function Find-Tool($explicit,$exe,$known) {
    if ($explicit) { return (Get-Item -LiteralPath $explicit -ErrorAction Stop).FullName }
    $cmd=Get-Command $exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($cmd) { return $cmd.Source }
    foreach ($item in $known) { if (Test-Path -LiteralPath $item -PathType Leaf) { return $item } }
    throw "Missing $exe. See BUILDING.md."
}
$env:LUME_INNOUNP=Find-Tool $InnoUnp 'innounp.exe' @("$env:LOCALAPPDATA\Microsoft\WinGet\Packages\JurgenRathlev.innounp_Microsoft.Winget.Source_8wekyb3d8bbwe\innounp.exe")
$env:LUME_ISCC=Find-Tool $Iscc 'ISCC.exe' @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe","${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe")
$inputArgs = if ($Installer) { @{Installer=$Installer} } else { @{AppDir=$AppDir} }
& "$PSScriptRoot\Prepare-Runtime.ps1" @inputArgs
& "$PSScriptRoot\Prepare-Taskbar.ps1" @inputArgs
& "$source\tests\scripts\package-remake.ps1" | Select-Object installer,bytes,sha256,payloadFiles,signature,notificationIdentity | Format-List
