[CmdletBinding()]
param([string]$Compiler)
$ErrorActionPreference = 'Stop'
if (-not $Compiler) {
    $sdkRoot = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
    $Compiler = Get-ChildItem -LiteralPath $sdkRoot -Directory |
        Sort-Object Name -Descending |
        ForEach-Object { Join-Path $_.FullName 'x64\fxc.exe' } |
        Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } |
        Select-Object -First 1
}
if (-not $Compiler -or -not (Test-Path -LiteralPath $Compiler -PathType Leaf)) {
    throw 'The Windows SDK shader compiler fxc.exe is required to regenerate shader bytecode.'
}
$sourcePath = Join-Path $PSScriptRoot 'dock_genie_shader.hlsl'
$repositoryPath = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..\..\..')).Path
$artifactPath = Join-Path $repositoryPath 'build-artifacts\native-rebuild\genie-shaders'
$null = New-Item -ItemType Directory -Path $artifactPath -Force
$temporaryPath = Join-Path $artifactPath ([Guid]::NewGuid().ToString('N') + '.bin')
try {
    $lines = [Collections.Generic.List[string]]::new()
    $lines.Add('// Generated from dock_genie_shader.hlsl by generate-genie-shaders.ps1.')
    $lines.Add('#pragma once')
    $lines.Add('namespace lume::platform::windows::dock_genie::shaders {')
    foreach ($stage in @(@('vs', 'VertexShader'), @('ps', 'PixelShader'))) {
        & $Compiler /nologo /T "$($stage[0])_4_0" /E $stage[0] /O1 /Fo $temporaryPath $sourcePath
        if ($LASTEXITCODE -ne 0) { throw "Shader compilation failed for $($stage[0])." }
        $bytes = [IO.File]::ReadAllBytes($temporaryPath)
        $lines.Add("inline constexpr unsigned char $($stage[1])[] = {")
        for ($offset = 0; $offset -lt $bytes.Length; $offset += 12) {
            $last = [Math]::Min($offset + 11, $bytes.Length - 1)
            $values = $bytes[$offset..$last] | ForEach-Object { '0x{0:X2}' -f $_ }
            $lines.Add('    ' + ($values -join ', ') + ',')
        }
        $lines.Add('};')
    }
    $lines.Add('}')
    [IO.File]::WriteAllText((Join-Path $PSScriptRoot 'dock_genie_shaders.h'),
        ($lines -join "`n") + "`n", [Text.UTF8Encoding]::new($false))
} finally {
    Remove-Item -LiteralPath $temporaryPath -ErrorAction SilentlyContinue
}
