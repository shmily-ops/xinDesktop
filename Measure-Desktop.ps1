#requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('original','local')][string]$Build,
    [Parameter(Mandatory)][ValidateSet('idle','wallpaper','dock','island','all','fullscreen','covered','lock')][string]$Scenario,
    [ValidateRange(10,14400)][int]$Seconds = 120,
    [ValidateRange(1,30)][int]$Interval = 5,
    [int]$ShellPid = 0,
    [switch]$IncludeGpu
)
$ErrorActionPreference = 'Stop'
$shells = @(Get-Process -Name LumeShell -ErrorAction SilentlyContinue | Where-Object { !$ShellPid -or $_.Id -eq $ShellPid })
if ($shells.Count -ne 1) { throw 'Start one LumeShell.exe, or select it with -ShellPid.' }
$shell = $shells[0]
$session = $shell.SessionId
$root = Join-Path $env:LOCALAPPDATA 'LumeLocal\Measurements'
[void][IO.Directory]::CreateDirectory($root)
$output = Join-Path $root ("$Build-$Scenario-" + (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '.csv')
Write-Host "Recording in 5 seconds. Set up the scenario manually. Output: $output"
Start-Sleep -Seconds 5
$clock = [Diagnostics.Stopwatch]::StartNew()
$previous = @{}
$gpuEnabled = $IncludeGpu.IsPresent
while (!$shell.HasExited) {
    $gpu = @{}
    if ($gpuEnabled) {
        try {
            # The busiest engine is not total GPU utilization. Leave missing counters blank.
            foreach ($engine in (Get-CimInstance -ClassName Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine)) {
                if ($engine.Name -match '^pid_(\d+)_') {
                    $key = [int]$Matches[1]
                    $gpu[$key] = [Math]::Max([double]$gpu[$key], [double]$engine.UtilizationPercentage)
                }
            }
        } catch { $gpuEnabled = $false; Write-Warning 'GPU counters unavailable; continuing without them.' }
    }
    $ids = @($shell.Id)
    $children = Get-CimInstance -ClassName Win32_Process -Filter "ParentProcessId=$($shell.Id)" -Property ProcessId,Name
    foreach ($child in $children) {
        if ($child.Name -in 'mpv.exe','LumeIconHost.exe','LumeMinimizeHost32.exe','LumeMinimizeHost64.exe') { $ids += [int]$child.ProcessId }
    }
    $ids += @(Get-Process -Name dwm -ErrorAction SilentlyContinue | Where-Object SessionId -eq $session | Select-Object -ExpandProperty Id)
    $current = @{}
    foreach ($proc in (Get-Process -Id $ids -ErrorAction SilentlyContinue)) {
        try {
            $now = $clock.Elapsed.TotalSeconds
            $cpu = $proc.CPU
            $key = $proc.Id
            $percent = $null
            if ($null -ne $cpu -and $previous.ContainsKey($key) -and $now -gt $previous[$key].at -and $cpu -ge $previous[$key].cpu) {
                $percent = [Math]::Round(100 * ($cpu - $previous[$key].cpu) / ($now - $previous[$key].at) / [Environment]::ProcessorCount, 3)
            }
            if ($null -ne $cpu) { $current[$key] = @{ at=$now; cpu=$cpu } }
            $row = [pscustomobject]@{
                build=$Build; scenario=$Scenario; elapsed_s=[Math]::Round($now,3); process=$proc.ProcessName; process_id=$key
                cpu_pct=$percent; working_bytes=$proc.WorkingSet64; private_bytes=$proc.PrivateMemorySize64
                threads=$proc.Threads.Count; handles=$proc.HandleCount; busiest_gpu_engine_pct=$gpu[$key]
            }
        } catch { continue }
        $row | Export-Csv -NoTypeInformation -Encoding UTF8 -Append -LiteralPath $output
    }
    $previous = $current
    $remaining = $Seconds - $clock.Elapsed.TotalSeconds
    if ($remaining -le 0) { break }
    Start-Sleep -Milliseconds ([int](1000 * [Math]::Min([double]$Interval, $remaining)))
}
$rows = Import-Csv -LiteralPath $output
$shellRows = @($rows | Where-Object { $_.process_id -eq $shell.Id -and $null -ne $_.cpu_pct -and $_.cpu_pct -ne '' })
if ($shellRows.Count -gt 1) {
    $cpuValues = $shellRows | ForEach-Object { [double]$_.cpu_pct } | Sort-Object
    $p95 = $cpuValues[[int][Math]::Floor(0.95 * ($cpuValues.Count - 1))]
    $p99 = $cpuValues[[int][Math]::Floor(0.99 * ($cpuValues.Count - 1))]
    $summary = [pscustomobject]@{
        build=$Build; scenario=$Scenario; duration_s=$clock.Elapsed.TotalSeconds
        samples=$shellRows.Count
        cpu_pct_avg=[Math]::Round(($cpuValues | Measure-Object -Average).Average,3)
        cpu_pct_p95=[Math]::Round($p95,3); cpu_pct_p99=[Math]::Round($p99,3); cpu_pct_max=[Math]::Round($cpuValues[$cpuValues.Count - 1],3)
        working_mb_max=[Math]::Round(($shellRows | ForEach-Object { [double]$_.working_bytes } |
            Measure-Object -Maximum).Maximum / 1MB,1)
        private_mb_max=[Math]::Round(($shellRows | ForEach-Object { [double]$_.private_bytes } |
            Measure-Object -Maximum).Maximum / 1MB,1)
        handles_max=($shellRows | ForEach-Object { [int]$_.handles } | Measure-Object -Maximum).Maximum
        threads_max=($shellRows | ForEach-Object { [int]$_.threads } | Measure-Object -Maximum).Maximum
        dwm_cpu_pct_avg=[Math]::Round((@($rows | Where-Object { $_.process -eq 'dwm' -and $null -ne $_.cpu_pct -and $_.cpu_pct -ne '' }) |
            ForEach-Object { [double]$_.cpu_pct } | Measure-Object -Average).Average,3)
        child_processes=($rows | Where-Object { $_.process_id -ne $shell.Id } | Select-Object -ExpandProperty process_id -Unique).Count
    }
    $summaryPath = Join-Path $root ("$Build-$Scenario-summary-" + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.csv')
    $summary | Export-Csv -NoTypeInformation -Encoding UTF8 -LiteralPath $summaryPath
    $summary | Format-Table
    Write-Host "Saved $summaryPath"
} else { if ($cpuValues.Count -gt 0) { Write-Host ('cpu samples: ' + $cpuValues.Count) } else { Write-Warning 'No CPU samples collected.' } }
Write-Host "Saved $output"
