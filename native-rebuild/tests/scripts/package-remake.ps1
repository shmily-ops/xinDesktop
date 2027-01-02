# Run after building the settings-shell preset. This only creates a local candidate.
[CmdletBinding()]
param(
    [string]$CertificateThumbprint = '',
    [ValidateSet('CurrentUser','LocalMachine')][string]$CertificateStoreLocation = 'CurrentUser',
    [uri]$TimestampUrl,
    [string]$SignToolPath,
    [string]$MakeAppxPath,
    # Optional, separate outputs of package-midnight.ps1 for unsigned local acceptance only.
    [ValidateNotNullOrEmpty()][string]$DeskPetBundle,
    [ValidateNotNullOrEmpty()][string]$MidnightBundle
)
$ErrorActionPreference = 'Stop'
if (($DeskPetBundle -or $MidnightBundle) -and $CertificateThumbprint) {
    throw 'Local companion bundles cannot be included in signed installers.'
}

function Get-LocalCompanionArchives([string]$Directory, [string]$Theme) {
    $symbol = if ($Theme -eq 'desk-pet') { 'DeskPet' } else { 'Midnight' }
    $header = Join-Path $source ("platform\windows\{0}_catalog.h" -f $Theme.Replace('-', '_'))
    $manifest = Get-Content -LiteralPath (Join-Path $Directory 'cursor-upload.json') -Raw | ConvertFrom-Json
    if ($manifest.schemaVersion -ne 1 -or @($manifest.files).Count -ne 2) {
        throw "Expected a $Theme runtime and preview from package-midnight.ps1."
    }
    $catalog = Get-Content -LiteralPath $header -Raw
    foreach ($role in 'Runtime', 'Preview') {
        $id = if ($role -eq 'Runtime') { $Theme } else { "$Theme-preview" }
        $entry = @($manifest.files | Where-Object id -CEQ $id)
        $pattern = '(?m)^inline const Pack ' + $symbol + $role + '\{\s*"' + $id +
            '",\s*"([^"]+)",\s*"([0-9a-f]{64})",\s*(\d+),\s*(\d+)\};'
        $pin = [regex]::Match($catalog, $pattern)
        if (!$pin.Success -or $entry.Count -ne 1 -or $entry[0].url -cne $pin.Groups[1].Value -or
            $entry[0].sha256 -cne $pin.Groups[2].Value -or $entry[0].size -ne [long]$pin.Groups[3].Value -or
            $entry[0].unpackedBytes -ne [long]$pin.Groups[4].Value) {
            throw "The local $id inventory does not match $header."
        }
        # Never follow localPath from a manifest. Only read the pinned files in this directory.
        $hash = $pin.Groups[2].Value
        $file = Join-Path $Directory "$id-$($hash.Substring(0,16)).zip"
        if ((Get-Item -LiteralPath $file).Length -ne $entry[0].size -or
            (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $hash) {
            throw "Invalid local archive: $file"
        }
        [pscustomobject]@{ symbol = $symbol; role = $role; id = $id; file = $file; sha256 = $hash }
    }
}

$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..\..')).Path
$source = Join-Path $repo 'native-rebuild'
$deskArchives = @(if ($DeskPetBundle) { Get-LocalCompanionArchives $DeskPetBundle 'desk-pet' })
$midnightArchives = @(if ($MidnightBundle) { Get-LocalCompanionArchives $MidnightBundle 'midnight' })
$localArchives = $deskArchives + $midnightArchives
$artifactEntry = Get-Item -LiteralPath (Join-Path $repo 'build-artifacts')
$artifactRoot = if ($artifactEntry.LinkType) { [string]$artifactEntry.Target } else { $artifactEntry.FullName }
$artifacts = Join-Path $artifactRoot 'native-rebuild'
$bin = Join-Path $repo 'build-artifacts\native-rebuild\settings-shell'
. (Join-Path $repo 'native-rebuild\tools\signing\Signing-Common.ps1')
. (Join-Path $repo 'native-rebuild\tools\signing\Sign-TaskbarPayload.ps1')
. (Join-Path $PSScriptRoot 'remake-signing.ps1')
$context = $null
$signingRecords = [Collections.Generic.List[object]]::new()
if ($CertificateThumbprint) {
    if (-not $TimestampUrl) { throw 'Certificate signing requires an RFC 3161 TimestampUrl.' }
    $context = New-LumeCodeSigningContext -CertificateThumbprint $CertificateThumbprint         -CertificateStoreLocation $CertificateStoreLocation -TimestampUrl $TimestampUrl -SignToolPath $SignToolPath
} elseif ($TimestampUrl -or $SignToolPath -or $MakeAppxPath -or $PSBoundParameters.ContainsKey('CertificateStoreLocation')) {
    throw 'Signing options require CertificateThumbprint.'
}
$cmake = Get-Content -LiteralPath (Join-Path $source 'CMakeLists.txt') -Raw
if ($cmake -notmatch 'project\(\s*IceNativeRebuild\s+VERSION\s+(\d+\.\d+\.\d+)\s') {
    throw 'Cannot resolve the Lume project version.'
}
$version = $Matches[1]
$run = [DateTime]::Now.ToString('yyyyMMdd-HHmmss-fff')
$output = Join-Path $artifacts "package-remake\$run"
$null = New-Item -ItemType Directory -Path $output
$taskbar = Initialize-RemakeSignedBuild -Repo $repo -Source $source -Bin $bin     -Output $output -Context $context -Records $signingRecords
$payload = @(
    'IceShell.exe'
    'IceSetupShutdown.exe'
    'IceGlass.dll'
    'IceGlass.NOTICE'
    'LumeMusic.NOTICE'
    'IceIconHost.exe'
    'IceMinimizeHost32.exe'
    'IceMinimizeHook32.dll'
    'IceMinimizeHost64.exe'
    'IceMinimizeHook64.dll'
    'IceMinimize.NOTICE.md'
    'IceMinimize.SOURCES.md'
    'avcodec-63.dll'
    'avformat-63.dll'
    'avutil-61.dll'
    'swscale-10.dll'
    'swresample-7.dll'
)
$installerScript = Join-Path $source 'packaging\IceRemakeSetup.iss'
$installerSource = Get-Content -LiteralPath $installerScript -Raw
# innounp retains the directory names and uninstall flags, not the ACLs or
# Pascal hooks. Check the creation policy here as well as the final payload.
$storageEntries = [regex]::Match($installerSource, '(?ms)^\[Dirs\]\s*(.*?)(?=^\[)').Groups[1].Value
foreach ($name in 'Data', 'Wallpapers') {
    $entry = 'Name: "{app}\' + $name + '"; Flags: uninsneveruninstall; BeforeInstall: CreateStorageDirectory(''' + $name + ''')'
    if (($storageEntries -split '\r?\n') -cnotcontains $entry) {
        throw "Expected a retained, privately provisioned $name directory in the installer."
    }
}
if ($installerSource -match '(?im)^[ \t]*(?:Name|Source):[^\r\n]*;\s*Permissions:' -or
    !$installerSource.Contains('D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICIIO;FA;;;CO)(A;;0x1000A4;;;BU)')) {
    throw 'The installer must preserve existing ACLs and allow users to create only their own storage directories.'
}
if ($installerSource -notmatch '(?m)^SetupMutex=Local\\Ice\.Remake\.Setup\.v1\r?$' -or
    $installerSource -match '(?m)^AppMutex=' -or
    $installerSource -notmatch '#include "installer_shutdown_common\.iss"') {
    throw 'Missing automatic upgrade shutdown or setup instance protection.'
}
# innounp omits some default directives from the reconstructed script.
if ($installerSource -notmatch '(?m)^UsePreviousAppDir=yes\r?$' -or
    $installerSource -notmatch '(?m)^DisableDirPage=no\r?$' -or
    $installerSource -notmatch '(?m)^PrivilegesRequired=admin\r?$') {
    throw 'Expected an always selectable manual installation directory, the existing installation path and administrator installation support.'
}
$iscc = if ($env:LUME_ISCC) { $env:LUME_ISCC } else { Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe' }
$innounp = if ($env:LUME_INNOUNP) { $env:LUME_INNOUNP } else {
    Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages\JurgenRathlev.innounp_Microsoft.Winget.Source_8wekyb3d8bbwe\innounp.exe'
}
foreach ($file in @($iscc, $innounp, $installerScript)) {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing packaging input: $file" }
}
$payload += $taskbar.payloadFiles
$desktopAssets = @(
    'dock\launchpad.png', 'dock\system-tray.png', 'dock\control-center.png', 'dock\recycle-bin.png'
    'weather\locations.json', 'moments\cover.jpg',
    'notifications\qq.png', 'notifications\wechat.png', 'notifications\water.png',
    'notifications\stand.png', 'notifications\sleep.png', 'notifications\severe.png',
    'notifications\rain.png', 'notifications\temperature.png', 'notifications\preview.png',
    'notifications\off-work.png', 'notifications\off-work-squidward.png',
    'notifications\off-work-squidward.wav', 'notifications\lume.png'
)
foreach ($name in $desktopAssets) {
    $original = Join-Path $source "ui\assets\$name"
    $staged = Join-Path $bin "ui\assets\$name"
    $null = New-Item -ItemType Directory -Path (Split-Path -Parent $staged) -Force
    Copy-Item -LiteralPath $original -Destination $staged -Force
    if ((Get-FileHash -LiteralPath $original -Algorithm SHA256).Hash -ne
        (Get-FileHash -LiteralPath $staged -Algorithm SHA256).Hash) {
        throw "Desktop asset staging differs from source: $name"
    }
    $payload += "ui\assets\$name"
}
$clockFonts = @(
    'GeosansLight.ttf'
    'Ruthligos.ttf'
    'Quicksand.otf'
    'Anurati.otf'
    'Allura.otf'
    'Futurist Fixed-width.ttf'
)
$fontDirectory = Join-Path $bin 'ui\assets\fonts'
$null = New-Item -ItemType Directory -Path $fontDirectory -Force
foreach ($name in $clockFonts) {
    $original = Join-Path $source "ui\assets\fonts\$name"
    $staged = Join-Path $fontDirectory $name
    if (-not (Test-Path -LiteralPath $original -PathType Leaf)) {
        throw "Missing original clock font: $original"
    }
    Copy-Item -LiteralPath $original -Destination $staged -Force
    if ((Get-FileHash -LiteralPath $original -Algorithm SHA256).Hash -ne
        (Get-FileHash -LiteralPath $staged -Algorithm SHA256).Hash) {
        throw "Clock font staging differs from source: $name"
    }
    $payload += "ui\assets\fonts\$name"
}
$factoryOriginal = Join-Path $source 'ui\assets\factory-profile'
$factoryStaged = Join-Path $bin 'ui\assets\factory-profile'
if (Test-Path -LiteralPath $factoryStaged) {
    Remove-Item -LiteralPath $factoryStaged -Recurse -Force
}
foreach ($file in Get-ChildItem -LiteralPath $factoryOriginal -Recurse -File) {
    $relative = $file.FullName.Substring($factoryOriginal.Length + 1)
    if ($relative -like 'Wallpapers\media\*') { continue }
    $target = Join-Path $factoryStaged $relative
    $null = New-Item -ItemType Directory -Path (Split-Path -Parent $target) -Force
    Copy-Item -LiteralPath $file.FullName -Destination $target -Force
    if ((Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash -ne
        (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash) {
        throw "Factory profile staging differs from source: $relative"
    }
}
$factoryManifest = Get-Content -LiteralPath (Join-Path $factoryOriginal 'Wallpapers\default-wallpaper.json') -Raw | ConvertFrom-Json
$factoryVideo = Join-Path $factoryStaged ("Wallpapers\media\{0}" -f $factoryManifest.file)
$null = New-Item -ItemType Directory -Path (Split-Path -Parent $factoryVideo) -Force
$factorySourceVideo = Join-Path $factoryOriginal ("Wallpapers\media\{0}" -f $factoryManifest.file)
$haveFactoryVideo = (Test-Path -LiteralPath $factoryVideo -PathType Leaf) -and
    ((Get-FileHash -LiteralPath $factoryVideo -Algorithm SHA256).Hash -eq $factoryManifest.sha256) -and
    ((Get-Item -LiteralPath $factoryVideo).Length -eq [long]$factoryManifest.sizeBytes)
if (-not $haveFactoryVideo -and (Test-Path -LiteralPath $factorySourceVideo -PathType Leaf) -and
    ((Get-FileHash -LiteralPath $factorySourceVideo -Algorithm SHA256).Hash -eq $factoryManifest.sha256) -and
    ((Get-Item -LiteralPath $factorySourceVideo).Length -eq [long]$factoryManifest.sizeBytes)) {
    Copy-Item -LiteralPath $factorySourceVideo -Destination $factoryVideo -Force
    $haveFactoryVideo = $true
}
if (-not $haveFactoryVideo) {
    $factoryDownload = "$factoryVideo.download"
    if (Test-Path -LiteralPath $factoryDownload) { Remove-Item -LiteralPath $factoryDownload -Force }
    Invoke-WebRequest -Uri $factoryManifest.sourceUrl -OutFile $factoryDownload
    if ((Get-Item -LiteralPath $factoryDownload).Length -ne [long]$factoryManifest.sizeBytes -or
        (Get-FileHash -LiteralPath $factoryDownload -Algorithm SHA256).Hash -ne $factoryManifest.sha256) {
        throw "Downloaded default wallpaper does not match its pinned hash."
    }
    Move-Item -LiteralPath $factoryDownload -Destination $factoryVideo -Force
}
foreach ($file in Get-ChildItem -LiteralPath $factoryStaged -Recurse -File) {
    $relative = $file.FullName.Substring($bin.Length + 1)
    $payload += $relative
}
$stage = Join-Path $output 'stage'
New-RemakeSignedStage -Source $source -Bin $bin -Stage $stage -Payload $payload     -Context $context -Records $signingRecords -Output $output -MakeAppxPath $MakeAppxPath | Out-Host
foreach ($archive in $localArchives) {
    $relative = "ui\assets\desk-pet-local\$($archive.sha256).zip"
    $staged = Join-Path $stage $relative
    $null = New-Item -ItemType Directory -Path (Split-Path -Parent $staged) -Force
    Copy-Item -LiteralPath $archive.file -Destination $staged
    if ((Get-FileHash -LiteralPath $staged -Algorithm SHA256).Hash -ne $archive.sha256) {
        throw "Staged companion archive differs from the pinned input: $relative"
    }
    $payload += $relative
}
$notificationIdentity = 'metadata-only-not-user-ready'
$identityHash = ''
if ($context) {
    $known = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($relative in $payload) { [void]$known.Add($relative) }
    foreach ($file in Get-ChildItem -LiteralPath $stage -Recurse -File) {
        $relative = $file.FullName.Substring($stage.Length + 1)
        if ($known.Add($relative)) { $payload += $relative }
    }
    $notificationIdentity = 'signed-auto-registration'
    $identityHash = (Get-FileHash -LiteralPath (Join-Path $stage 'notification-identity\Lume.NotificationIdentity.msix')).Hash
}
$payloadHashes = [ordered]@{}
foreach ($relative in $payload) {
    $file = Join-Path $stage $relative
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing staged packaging input: $file" }
    $payloadHashes[$relative] = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash
}
$head = (Select-String -LiteralPath (Join-Path $repo 'SOURCE-REVISION.txt') -Pattern '^Client: ([0-9a-f]{40})$').Matches[0].Groups[1].Value
$dirty = $null
if ((Test-Path -LiteralPath (Join-Path $repo '.git')) -and (Get-Command git -ErrorAction SilentlyContinue)) {
    $head = & git -C $repo rev-parse HEAD
    if ($LASTEXITCODE) { throw 'Cannot read the source revision.' }
    $changes = @(& git -C $repo status --porcelain --untracked-files=all)
    if ($LASTEXITCODE) { throw 'Cannot inspect the source worktree.' }
    $dirty = $changes.Count -gt 0
}
$setup = Join-Path $output "IceSetup-$version.exe"
$extract = Join-Path $output 'extracted'
$compiler = $null
$compilerArgs = @("/DRemakeVersion=$version", "/DRemakeBin=$stage", "/DRemakeOutput=$output")
foreach ($archive in $localArchives) {
    $compilerArgs += "/DLocal$($archive.symbol)$($archive.role)=$($archive.sha256)"
}
if ($context) {
    $compiler = New-RemakeCompilerSigningArguments -Repo $repo -Output $output -Context $context
    $compilerArgs += $compiler.arguments
    $compilerArgs += "/DNotificationIdentityPackageSha256=$identityHash"
}
$compilerArgs += $installerScript
$previousSigningConfiguration = [Environment]::GetEnvironmentVariable('LUME_SIGNING_CONFIGURATION','Process')
try {
    if ($context) { [Environment]::SetEnvironmentVariable('LUME_SIGNING_CONFIGURATION',$compiler.config,'Process') }
    & $iscc @compilerArgs *> (Join-Path $output 'compile.log')
    $compilerExit = $LASTEXITCODE
} finally {
    [Environment]::SetEnvironmentVariable('LUME_SIGNING_CONFIGURATION',$previousSigningConfiguration,'Process')
}
$LASTEXITCODE = $compilerExit
if ($LASTEXITCODE -ne 0) { throw "Installer compilation failed. See $output\compile.log" }
& $innounp -x -q -b "-d$extract" $setup *> (Join-Path $output 'extract.log')
if ($LASTEXITCODE -ne 0) { throw "Extraction failed. See $output\extract.log" }
# innounp also emits a reconstructed script alongside the actual payload.
$metadata = Join-Path $extract 'install_script.iss'
$settings = Get-Content -LiteralPath $metadata
foreach ($name in 'Data', 'Wallpapers') {
    $entry = 'Name: "{app}\' + $name + '"; Flags: uninsneveruninstall'
    if (@($settings | Where-Object { $_.Trim() -ceq $entry }).Count -ne 1) {
        throw "Extracted installer must retain the $name directory on uninstall."
    }
}
if ($settings -notcontains 'AppId={{8B29B016-65A4-4F35-8F0A-F6D7B9C10101}' -or
    $settings -cnotcontains 'AppName=Ice' -or
    $settings -notcontains "AppVersion=$version" -or
    $settings -notcontains 'DefaultDirName={code:DefaultLumeDir}' -or
    @($settings | Where-Object { $_ -match '^AppMutex=' }).Count -ne 0 -or
    @($settings | Where-Object { $_ -match '^PrivilegesRequired=' -and $_ -ne 'PrivilegesRequired=admin' }).Count -ne 0 -or
    $settings -contains '[Registry]') {
    throw 'Unexpected installer identity, destination or registry configuration.'
}
$files = @(Get-ChildItem -LiteralPath $extract -Recurse -Force -File | Where-Object FullName -ne $metadata)
$extractedApp = Join-Path $extract '{app}'
$packagedCursors = @($files | Where-Object Extension -in '.ani', '.cur')
if ($packagedCursors.Count -ne 0 -or @($files | Where-Object Name -Match '(?i)midnight|desk-?pet').Count -ne 0) {
    throw 'All cursor themes must be downloaded. Cursor files leaked into the installer.'
}
if ($files.Count -ne $payload.Count) {
    throw "Unexpected installer payload. See $extract"
}
foreach ($relative in $payload) {
    $file = Join-Path $extractedApp $relative
    if ($files.FullName -notcontains $file) { throw "Missing extracted file: $file" }
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $payloadHashes[$relative]) {
        throw "The extracted file differs from the tested build: $relative"
    }
}
foreach ($binary in @($setup, (Join-Path $extractedApp 'IceShell.exe'))) {
    $info = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($binary)
    if ($info.ProductName.Trim() -cne 'Ice' -or $info.ProductVersion.Trim() -ne $version -or
        $info.FileVersion.Trim() -ne $version) {
        throw "Unexpected product name or version in $binary"
    }
}
if ($context) {
    Complete-RemakeSignedPackage -Setup $setup -ExtractedApp $extractedApp -Output $output         -Context $context -Records $signingRecords -Compiler $compiler
}
# Ensure the bundled FFmpeg runtime loads without relying on developer tools on PATH.
$ffmpegRuntime = @('avcodec-63.dll', 'avformat-63.dll', 'avutil-61.dll', 'swscale-10.dll', 'swresample-7.dll')
foreach ($name in $ffmpegRuntime) {
    if (-not (Test-Path -LiteralPath (Join-Path $extractedApp $name) -PathType Leaf)) {
        throw "Missing extracted FFmpeg runtime: $name"
    }
}
$probeScript = Join-Path $output 'probe-ffmpeg-runtime.ps1'
@'
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class NativeProbe {
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr LoadLibraryW(string path);
    [DllImport("kernel32")]
    public static extern bool FreeLibrary(IntPtr handle);
}
"@
$dir = $env:LUME_PROBE_DIR
foreach ($name in @('avcodec-63.dll', 'avformat-63.dll', 'swscale-10.dll', 'swresample-7.dll')) {
    $handle = [NativeProbe]::LoadLibraryW((Join-Path $dir $name))
    if ($handle -eq [IntPtr]::Zero) {
        throw "Failed to load $name (Win32 error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))"
    }
    [void][NativeProbe]::FreeLibrary($handle)
}
'@ | Set-Content -LiteralPath $probeScript -Encoding utf8
$probePowerShell = (Get-Command pwsh -ErrorAction SilentlyContinue).Source
if (!$probePowerShell) { $probePowerShell = (Get-Process -Id $PID).Path }
$probe = [System.Diagnostics.ProcessStartInfo]::new()
$probe.WorkingDirectory = $extractedApp
$probe.FileName = $probePowerShell
$probe.Arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$probeScript`""
$probe.UseShellExecute = $false
$probe.CreateNoWindow = $true
$probe.RedirectStandardOutput = $true
$probe.RedirectStandardError = $true
$probe.EnvironmentVariables['PATH'] = "$env:SystemRoot\System32;$env:SystemRoot"
$probe.EnvironmentVariables['LUME_PROBE_DIR'] = $extractedApp
$player = [System.Diagnostics.Process]::Start($probe)
try {
    $stdout = $player.StandardOutput.ReadToEndAsync()
    $stderr = $player.StandardError.ReadToEndAsync()
    if (-not $player.WaitForExit(20000)) {
        $player.Kill()
        $player.WaitForExit()
        throw 'Packaged FFmpeg runtime probe timed out.'
    }
    ($stdout.GetAwaiter().GetResult() + $stderr.GetAwaiter().GetResult()) |
        Set-Content -LiteralPath (Join-Path $output 'clean-path-ffmpeg-runtime.txt') -Encoding utf8
    if ($player.ExitCode -ne 0) { throw 'Packaged FFmpeg runtime probe failed.' }
} finally { $player.Dispose() }
$result = [pscustomobject]@{
    installer = $setup
    sha256 = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash
    bytes = (Get-Item -LiteralPath $setup).Length
    signature = (Get-AuthenticodeSignature -LiteralPath $setup).Status.ToString()
    revision = $head
    dirty = $dirty
    extractedExe = Join-Path $extractedApp 'IceShell.exe'
    payloadSHA256 = $payloadHashes['IceShell.exe']
    payloadFilesSHA256 = $payloadHashes
    taskbarStaticValidation = $taskbar.staticValidation
    taskbarManifestSHA256 = $taskbar.filesSHA256['SHA256SUMS.txt']
    notificationIdentity = $notificationIdentity
    notificationIdentityPackageSha256 = $identityHash
    signingEvidence = $(if ($context) { 'signing-evidence.json' } else { '' })
    stage = $stage
    payloadFiles = $payload.Count
    implementation = 'settings-shell'
}
if ($deskArchives.Count) {
    $result | Add-Member -NotePropertyName localDeskPetBundle -NotePropertyValue @($deskArchives | Select-Object id, sha256)
}
if ($midnightArchives.Count) {
    $result | Add-Member -NotePropertyName localMidnightBundle -NotePropertyValue @($midnightArchives | Select-Object id, sha256)
}
$result | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath (Join-Path $output 'verification.json') -Encoding utf8
$result
