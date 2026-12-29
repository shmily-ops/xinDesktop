# Included by package-remake.ps1. The selected private key stays in its provider.
function Get-RemakeOwnedSigningFiles {
    @('LumeShell.exe', 'LumeSetupShutdown.exe', 'LumeGlass.dll', 'LumeIconHost.exe',
        'LumeMinimizeHost32.exe', 'LumeMinimizeHook32.dll', 'LumeMinimizeHost64.exe',
        'LumeMinimizeHook64.dll', 'wallpaper-runtime\lume-mpv-stream.dll')
}

function Get-RemakeTaskbarEvidence {
    param([string]$Source, [string]$Bin, [string]$NativeSource)
    $manifest = Join-Path $Source 'SHA256SUMS.txt'
    $hashes = [ordered]@{}
    foreach ($line in Get-Content -LiteralPath $manifest) {
        if ($line -notmatch '^([A-F0-9]{64}) \*([A-Za-z0-9_./-]+)$') {
            throw 'Invalid signed taskbar manifest.'
        }
        $relative = $Matches[2]
        if ($hashes.Contains($relative) -or $relative.StartsWith('/') -or
            @($relative.Split('/') | Where-Object { $_ -in '.', '..', '' }).Count) {
            throw 'Unexpected signed taskbar path.'
        }
        $hashes[$relative] = $Matches[1]
    }
    $hashes['SHA256SUMS.txt'] = (Get-FileHash -LiteralPath $manifest -Algorithm SHA256).Hash
    $destination = Join-Path $Bin 'taskbar-runtime'
    $actual = @(Get-ChildItem -LiteralPath $destination -Recurse -File)
    if ($actual.Count -ne $hashes.Count) { throw 'The built signed taskbar staging has unexpected files.' }
    foreach ($relative in $hashes.Keys) {
        foreach ($root in @($Source, $destination)) {
            $file = Join-Path $root $relative
            if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $hashes[$relative]) {
                throw "Signed taskbar copy changed: $file"
            }
        }
    }
    $reportText = & node (Join-Path $NativeSource 'vendor\taskbar-runtime\verify-dependencies.mjs') $Source
    if ($LASTEXITCODE) { throw 'Signed taskbar static validation failed.' }
    $report = ($reportText -join "`n") | ConvertFrom-Json
    if (-not $report.passed) { throw 'Signed taskbar architecture or dependencies failed validation.' }
    [pscustomobject]@{
        source = $Source
        destination = $destination
        staticValidation = $report
        payloadFiles = @($hashes.Keys | ForEach-Object { 'taskbar-runtime\' + $_.Replace('/', '\') })
        filesSHA256 = $hashes
    }
}

function Add-RemakeSigningRecord {
    param($Records, $Record, [string]$Role, [string]$Relative)
    $Record | Add-Member -NotePropertyName role -NotePropertyValue $Role -Force
    $Record | Add-Member -NotePropertyName relativePath -NotePropertyValue $Relative -Force
    $Records.Add($Record)
}

function Initialize-RemakeSignedBuild {
    param([string]$Repo, [string]$Source, [string]$Bin, [string]$Output, $Context, $Records)
    $repoEntry = Get-Item -LiteralPath $Repo
    $physicalRepo = if ($repoEntry.LinkType) { [string]$repoEntry.Target } else { $repoEntry.FullName }
    $taskbarSource = Join-Path $physicalRepo 'native-rebuild\vendor\taskbar-runtime\2026.1'
    $configureArgs = @('--preset', 'settings-shell', '-S', $Source,
        '-DLUME_NOTIFICATION_IDENTITY_REUSE_VERSION=')
    if ($Context) {
        $signedTaskbar = Join-Path $Output 'signed-taskbar-runtime'
        & {
            foreach ($record in New-LumeSignedTaskbarPayload -SourceDirectory $taskbarSource `
                    -DestinationDirectory $signedTaskbar -Context $Context) {
                $Records.Add($record)
            }
        } *> (Join-Path $Output 'signing-taskbar.log')
        $taskbarSource = $signedTaskbar
        $cache = Join-Path $Output 'signing-publisher.cmake'
        Write-LumeSigningCMakeCache -Context $Context -Path $cache
        $configureArgs += @('-C', $cache, "-DLUME_SIGNED_TASKBAR_SOURCE:PATH=$signedTaskbar")
    } else {
        $taskbarSource = Join-Path $Repo 'build-artifacts\native-rebuild\official-taskbar'
        if ((Get-FileHash -LiteralPath (Join-Path $taskbarSource 'SHA256SUMS.txt')).Hash -ne '3AA5E2424DCFFC831983B5607AC3E066EF78A5061A6DA46AD9BD04CC526F2F34') {
            throw 'Missing or invalid taskbar files. Use Build.cmd with -Installer or -AppDir.'
        }
        $configureArgs += @("-DLUME_SIGNED_TASKBAR_SOURCE:PATH=$taskbarSource", '-DLUME_NOTIFICATION_IDENTITY_PUBLISHER=CN=LumeDesktop')

    }
    Push-Location -LiteralPath $Source
    try {
        & cmake @configureArgs *> (Join-Path $Output 'configure.log')
        if ($LASTEXITCODE) {
            Get-Content -LiteralPath (Join-Path $Output 'configure.log') -Tail 30 | Out-Host
            throw "Build configuration failed. See $Output\configure.log"
        }
        & cmake --build $Bin --target LumeSettingsShell LumeIconHost --parallel $env:CMAKE_BUILD_PARALLEL_LEVEL *> (Join-Path $Output 'build.log')
        if ($LASTEXITCODE) {
            Get-Content -LiteralPath (Join-Path $Output 'build.log') -Tail 30 | Out-Host
            throw "Package build failed. See $Output\build.log"
        }
    } finally { Pop-Location }
    Get-RemakeTaskbarEvidence -Source $taskbarSource -Bin $Bin -NativeSource $Source
}

function New-RemakeSignedStage {
    param([string]$Source, [string]$Bin, [string]$Stage, [string[]]$Payload, $Context, $Records,
        [string]$Output, [string]$MakeAppxPath)
    $null = New-Item -ItemType Directory -Path $Stage
    foreach ($relative in $Payload) {
        $from = Join-Path $Bin $relative
        $to = Join-Path $Stage $relative
        $null = New-Item -ItemType Directory -Path (Split-Path -Parent $to) -Force
        Copy-Item -LiteralPath $from -Destination $to
        if ((Get-FileHash -LiteralPath $from).Hash -ne (Get-FileHash -LiteralPath $to).Hash) {
            throw "Staged copy changed: $relative"
        }
    }
    if (-not $Context) { return }
    & {
        foreach ($relative in Get-RemakeOwnedSigningFiles) {
            $record = Invoke-LumeCodeSignFile -Path (Join-Path $Stage $relative) -Context $Context
            Add-RemakeSigningRecord $Records $record 'owned-product' $relative.Replace('\', '/')
        }
    } *> (Join-Path $Output 'signing-products.log')
    $identityRoot = Join-Path $Bin 'notification-identity'
    $identityFiles = @('AppxManifest.xml', 'identity-config.json', 'README.md', 'Identity-Common.ps1',
        'Register-NotificationIdentity.ps1', 'Remove-NotificationIdentity.ps1',
        'Assets\Square44x44Logo.png', 'Assets\Square150x150Logo.png', 'Assets\StoreLogo.png')
    foreach ($relative in $identityFiles) {
        $target = Join-Path $Stage ('notification-identity\' + $relative)
        $null = New-Item -ItemType Directory -Path (Split-Path -Parent $target) -Force
        Copy-Item -LiteralPath (Join-Path $identityRoot $relative) -Destination $target
    }
    . (Join-Path $identityRoot 'Identity-Common.ps1')
    $stream = [IO.File]::OpenRead((Join-Path $identityRoot 'AppxManifest.xml'))
    try { $manifest = Read-LumeIdentityXml $stream } finally { $stream.Dispose() }
    Copy-LumeIdentityExternalAssets $manifest $identityRoot $Stage
    $package = Join-Path $Output 'Lume.NotificationIdentity.msix'
    $arguments = @{
        IdentityDirectory = $identityRoot
        OutputPath = $package
        CertificateThumbprint = $Context.Thumbprint
        CertificateStoreLocation = $Context.CertificateStoreLocation
        TimestampUrl = $Context.TimestampUrl
        SignToolPath = $Context.SignToolPath
    }
    if ($MakeAppxPath) { $arguments.MakeAppxPath = $MakeAppxPath }
    & {
        & (Join-Path $Source 'packaging\notification-identity\Build-NotificationIdentityPackage.ps1') @arguments | Out-Host
        if ($LASTEXITCODE) { throw 'Notification identity packaging failed.' }
        $config = Get-Content -LiteralPath (Join-Path $identityRoot 'identity-config.json') -Raw | ConvertFrom-Json
        $null = Assert-LumeSignedIdentityPackage $package $config
        Copy-Item -LiteralPath $package -Destination (Join-Path $Stage 'notification-identity\Lume.NotificationIdentity.msix')
        $record = Assert-LumeSignedFile $package $Context
        Add-RemakeSigningRecord $Records $record 'notification-identity' 'notification-identity/Lume.NotificationIdentity.msix'
    } *> (Join-Path $Output 'signing-notification-identity.log')
}

function New-RemakeCompilerSigningArguments {
    param([string]$Repo, [string]$Output, $Context)
    $callbacks = Join-Path $Output 'signing-compiler-callbacks'
    $uninstallers = Join-Path $Output 'signed-uninstallers'
    $null = New-Item -ItemType Directory -Path $callbacks, $uninstallers
    $config = Join-Path $Output 'signing-configuration.json'
    [ordered]@{
        Thumbprint=$Context.Thumbprint
        Subject=$Context.Subject
        CertificateStoreLocation=$Context.CertificateStoreLocation
        TimestampUrl=$Context.TimestampUrl
        SignToolPath=$Context.SignToolPath
        EvidenceDirectory=$callbacks
    } | ConvertTo-Json | Set-Content -LiteralPath $config -Encoding utf8
    $command = New-LumeInnoSigningCommand -PowerShellPath `
        (Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe') `
        -HelperPath (Join-Path $Repo 'native-rebuild\tools\signing\Invoke-FileSigning.ps1')
    [pscustomobject]@{
        config = $config
        callbacks = $callbacks
        uninstallers = $uninstallers
        arguments = @('/DLumeCodeSigning=1', "/DSignedUninstallerDirectory=$uninstallers", "/SLumeSign=$command")
    }
}

function Complete-RemakeSignedPackage {
    param([string]$Setup, [string]$ExtractedApp, [string]$Output, $Context, $Records, $Compiler)
    & {
        $record = Assert-LumeSignedFile $Setup $Context
        Add-RemakeSigningRecord $Records $record 'installer' ([IO.Path]::GetFileName($Setup))
        $callbacks = @(Get-ChildItem -LiteralPath $Compiler.callbacks -File -Filter '*.json' |
            ForEach-Object { Get-Content -LiteralPath $_.FullName -Raw | ConvertFrom-Json })
        $prefix = [IO.Path]::GetFullPath($Compiler.uninstallers).TrimEnd('\','/') + '\'
        $uninstallers = @($callbacks | Where-Object {
            [IO.Path]::GetFullPath([string]$_.path).StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)
        })
        if (-not $uninstallers.Count) { throw 'The compiler produced no signed uninstaller evidence.' }
        foreach ($entry in $uninstallers) {
            $record = Assert-LumeRetainedSigningRecord $entry $Context $Compiler.callbacks
            Add-RemakeSigningRecord $Records $record 'uninstaller-template' `
                ('signing-compiler-callbacks/' + [IO.Path]::GetFileName($record.path))
        }
        foreach ($relative in Get-RemakeOwnedSigningFiles) {
            $record = Assert-LumeSignedFile (Join-Path $ExtractedApp $relative) $Context
            Add-RemakeSigningRecord $Records $record 'extracted-owned-product' ('{app}/' + $relative.Replace('\', '/'))
        }
        foreach ($relative in Get-LumeTaskbarSigningFiles) {
            $record = Assert-LumeSignedFile (Join-Path $ExtractedApp ('taskbar-runtime/' + $relative)) $Context
            Add-RemakeSigningRecord $Records $record 'extracted-taskbar-product' ('{app}/taskbar-runtime/' + $relative)
        }
        $relative = 'notification-identity/Lume.NotificationIdentity.msix'
        $record = Assert-LumeSignedFile (Join-Path $ExtractedApp $relative) $Context
        Add-RemakeSigningRecord $Records $record 'extracted-notification-identity' ('{app}/' + $relative)
        [ordered]@{
            schemaVersion=1
            subject=$Context.Subject
            thumbprint=$Context.Thumbprint
            timestampUrl=$Context.TimestampUrl
            products=@($Records.ToArray())
            compilerCallbacks=$callbacks
        } | ConvertTo-Json -Depth 7 | Set-Content -LiteralPath (Join-Path $Output 'signing-evidence.json') -Encoding utf8
    } *> (Join-Path $Output 'verify-signatures.log')
}
