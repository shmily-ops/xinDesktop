# Only the pinned local validation payload may accompany the native shell.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Bin)
$ErrorActionPreference = 'Stop'
$runtime = Join-Path $PSScriptRoot '..\..\..\build-artifacts\native-rebuild\wallpaper-runtime'
$destination = Join-Path $Bin 'wallpaper-runtime'
$plugin = Join-Path $Bin 'lume-mpv-stream.dll'
if (-not (Test-Path -LiteralPath $plugin -PathType Leaf)) { throw "Missing built wallpaper plugin: $plugin" }
$hashes = @{
    'mpv.exe' = '3BA74E88277E76E830967BEA421E63492A43603F6950858B1217CC57C2D1A4E5'
    'd3dcompiler_43.dll' = '4B074A3976399DC735484F5D43D04B519B7BDEE8AC719D9AB8ED6BD4E6BE0345'
}
foreach ($name in $hashes.Keys) {
    $file = Join-Path $runtime $name
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing validation runtime: $file" }
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $hashes[$name]) {
        throw "Unexpected validation runtime hash: $file"
    }
}
$null = New-Item -ItemType Directory -Path $destination -Force
foreach ($name in $hashes.Keys) {
    Copy-Item -LiteralPath (Join-Path $runtime $name) -Destination $destination -Force
}
Copy-Item -LiteralPath $plugin -Destination $destination -Force
@"
Lume 壁纸本机验收运行时

本目录只用于本机功能验收，不代表正式商业发行载荷。
播放器来自原版只读目录的验证副本，完整 mpv/FFmpeg/libplacebo 构建来源和依赖许可仍在审计。
请在正式发行前完成来源、哈希、依赖和许可证核对。

mpv.exe SHA-256: $($hashes['mpv.exe'])
"@ | Set-Content -LiteralPath (Join-Path $destination 'VALIDATION-ONLY.txt') -Encoding utf8
