<#
.SYNOPSIS
Verifies the installed Ice desktop shell's foreground / window-layer behavior.

.DESCRIPTION
Modes:
  Audit   Read-only snapshot of IceShell windows, window_layer roles and foreground health.
  Hotkey  Automated focus lifecycle checks:
            - Win+Insert summon/dismiss on the normal desktop
            - Win+Insert summon/dismiss over a synthetic fullscreen window
            - Win+D desktop round-trip
  Watch   Passive foreground monitor for manual panel testing.
  All     Audit + Hotkey and writes a timestamped report to %TEMP%.
#>
param(
    [ValidateSet('Audit', 'Hotkey', 'Watch', 'All')]
    [string]$Mode = 'All',
    [int]$Seconds = 60
)

$ErrorActionPreference = 'Stop'
$VK_D = 0x44
$VK_INSERT = 0x2D

if (-not ('IceFocusVerifyNative' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Diagnostics;
using System.Threading;

public static class IceFocusVerifyNative
{
    public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);
    public delegate IntPtr WndProc(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);

    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct WNDCLASSEX
    {
        public uint cbSize;
        public uint style;
        public WndProc lpfnWndProc;
        public int cbClsExtra;
        public int cbWndExtra;
        public IntPtr hInstance;
        public IntPtr hIcon;
        public IntPtr hCursor;
        public IntPtr hbrBackground;
        public string lpszMenuName;
        public string lpszClassName;
        public IntPtr hIconSm;
    }

    public class WindowInfo
    {
        public long Hwnd;
        public uint Pid;
        public string Process = "";
        public string Class = "";
        public string Title = "";
        public bool Visible;
        public bool Iconic;
        public long Role;
        public bool Suppressed;
        public long ExStyle;
        public long Owner;
        public int Left, Top, Right, Bottom;
        public bool Topmost { get { return (ExStyle & 0x8) != 0; } }
    }

    [DllImport("user32.dll")]
    public static extern bool EnumWindows(EnumProc callback, IntPtr lParam);
    [DllImport("user32.dll")]
    public static extern bool IsWindow(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool IsIconic(IntPtr hWnd);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassNameW(IntPtr hWnd, StringBuilder buffer, int capacity);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowTextW(IntPtr hWnd, StringBuilder buffer, int capacity);
    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr GetPropW(IntPtr hWnd, string name);
    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")]
    public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern IntPtr GetWindow(IntPtr hWnd, uint cmd);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")]
    public static extern IntPtr GetWindowLongPtr(IntPtr hWnd, int index);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")]
    public static extern bool ShowWindow(IntPtr hWnd, int cmd);
    [DllImport("user32.dll")]
    public static extern bool DestroyWindow(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extraInfo);
    [DllImport("user32.dll")]
    public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool attach);
    [DllImport("kernel32.dll")]
    public static extern uint GetCurrentThreadId();
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr GetModuleHandleW(string name);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern ushort RegisterClassExW(ref WNDCLASSEX wc);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr DefWindowProcW(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr CreateWindowExW(uint exStyle, string className, string title, uint style,
        int x, int y, int width, int height, IntPtr parent, IntPtr menu, IntPtr instance, IntPtr param);
    [DllImport("user32.dll")]
    static extern int GetSystemMetrics(int index);
    [DllImport("gdi32.dll")]
    static extern IntPtr GetStockObject(int index);

    static WndProc _probeProc;
    static bool _probeClassRegistered;

    public static WindowInfo Info(IntPtr hWnd)
    {
        var info = new WindowInfo();
        info.Hwnd = hWnd.ToInt64();
        if (hWnd == IntPtr.Zero || !IsWindow(hWnd)) return info;
        var text = new StringBuilder(512);
        GetClassNameW(hWnd, text, text.Capacity);
        info.Class = text.ToString();
        text.Clear();
        GetWindowTextW(hWnd, text, text.Capacity);
        info.Title = text.ToString();
        uint pid = 0;
        GetWindowThreadProcessId(hWnd, out pid);
        info.Pid = pid;
        if (pid != 0)
        {
            try { info.Process = Process.GetProcessById((int)pid).ProcessName; }
            catch { info.Process = ""; }
        }
        info.Visible = IsWindowVisible(hWnd);
        info.Iconic = IsIconic(hWnd);
        info.Role = GetPropW(hWnd, "LumeLayerRole").ToInt64();
        info.Suppressed = GetPropW(hWnd, "LumeLayerSuppressed") != IntPtr.Zero;
        info.ExStyle = GetWindowLongPtr(hWnd, -20).ToInt64();
        info.Owner = GetWindow(hWnd, 4).ToInt64();
        RECT rect;
        if (GetWindowRect(hWnd, out rect))
        {
            info.Left = rect.Left;
            info.Top = rect.Top;
            info.Right = rect.Right;
            info.Bottom = rect.Bottom;
        }
        return info;
    }

    public static List<WindowInfo> AllWindows()
    {
        var list = new List<WindowInfo>();
        EnumWindows(delegate(IntPtr hWnd, IntPtr lParam)
        {
            list.Add(Info(hWnd));
            return true;
        }, IntPtr.Zero);
        return list;
    }

    public static bool ForceForeground(IntPtr hWnd)
    {
        if (hWnd == IntPtr.Zero || !IsWindow(hWnd)) return false;
        if (GetForegroundWindow() == hWnd) return true;
        SetForegroundWindow(hWnd);
        if (GetForegroundWindow() == hWnd) return true;
        var front = GetForegroundWindow();
        uint pid = 0;
        uint frontThread = front == IntPtr.Zero ? 0 : GetWindowThreadProcessId(front, out pid);
        uint self = GetCurrentThreadId();
        bool attached = frontThread != 0 && frontThread != self &&
                        AttachThreadInput(self, frontThread, true);
        SetForegroundWindow(hWnd);
        if (attached) AttachThreadInput(self, frontThread, false);
        return GetForegroundWindow() == hWnd;
    }

    public static void SendWinChord(byte virtualKey, bool extended)
    {
        UIntPtr extra = UIntPtr.Zero;
        uint downFlags = extended ? 1u : 0u;
        uint upFlags = downFlags | 2u;
        keybd_event(0x5B, 0, 0, extra);
        Thread.Sleep(30);
        keybd_event(virtualKey, 0, downFlags, extra);
        Thread.Sleep(35);
        keybd_event(virtualKey, 0, upFlags, extra);
        Thread.Sleep(25);
        keybd_event(0x5B, 0, 2, extra);
        Thread.Sleep(30);
    }

    public static IntPtr CreateFullscreenProbe()
    {
        if (!_probeClassRegistered)
        {
            _probeProc = delegate(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam)
            {
                return DefWindowProcW(hWnd, msg, wParam, lParam);
            };
            var wc = new WNDCLASSEX();
            wc.cbSize = (uint)Marshal.SizeOf(typeof(WNDCLASSEX));
            wc.lpfnWndProc = _probeProc;
            wc.hInstance = GetModuleHandleW(null);
            wc.hbrBackground = GetStockObject(4);
            wc.lpszClassName = "IceFocusVerifyFullscreenProbe";
            ushort atom = RegisterClassExW(ref wc);
            if (atom == 0 && Marshal.GetLastWin32Error() != 1410) return IntPtr.Zero;
            _probeClassRegistered = true;
        }
        int width = GetSystemMetrics(0);
        int height = GetSystemMetrics(1);
        if (width <= 0 || height <= 0) return IntPtr.Zero;
        IntPtr hWnd = CreateWindowExW(0x80, "IceFocusVerifyFullscreenProbe",
            "Ice Focus Verify Fullscreen", 0x90000000, 0, 0, width, height,
            IntPtr.Zero, IntPtr.Zero, GetModuleHandleW(null), IntPtr.Zero);
        if (hWnd != IntPtr.Zero)
        {
            ShowWindow(hWnd, 5);
            ForceForeground(hWnd);
        }
        return hWnd;
    }
}
'@
}

$script:lines = [System.Collections.Generic.List[string]]::new()
$script:checks = [System.Collections.Generic.List[object]]::new()

function Write-ReportLine {
    param([string]$Text = '', [string]$Color = 'Gray')
    $script:lines.Add($Text) | Out-Null
    if ($Color -eq '') { Write-Host $Text } else { Write-Host $Text -ForegroundColor $Color }
}

function Add-Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '', [ValidateSet('FAIL', 'WARN', 'SKIP')][string]$FailAs = 'FAIL')
    $status = if ($Ok) { 'PASS' } else { $FailAs }
    $script:checks.Add([pscustomobject]@{ Name = $Name; Status = $status; Detail = $Detail }) | Out-Null
    $color = switch ($status) {
        'PASS' { 'Green' }
        'FAIL' { 'Red' }
        'WARN' { 'Yellow' }
        'SKIP' { 'DarkYellow' }
    }
    Write-ReportLine ("[{0}] {1}{2}" -f $status, $Name, $(if ($Detail) { " - $Detail" } else { '' })) $color
}

function Add-Skip {
    param([string]$Name, [string]$Detail = '')
    $script:checks.Add([pscustomobject]@{ Name = $Name; Status = 'SKIP'; Detail = $Detail }) | Out-Null
    Write-ReportLine ("[SKIP] {0}{1}" -f $Name, $(if ($Detail) { " - $Detail" } else { '' })) DarkYellow
}

function Get-RoleName([long]$Role) {
    switch ($Role) {
        1 { 'Desktop' }
        2 { 'Popup' }
        3 { 'Editor' }
        4 { 'ExplicitTool' }
        5 { 'Island' }
        default { 'none' }
    }
}

function Format-Window([object]$W) {
    if (-not $W -or $W.Hwnd -eq 0) { return '<none>' }
    $role = Get-RoleName $W.Role
    $size = "{0},{1},{2},{3}" -f $W.Left, $W.Top, $W.Right, $W.Bottom
    return ("{0} [{1}] pid={2} vis={3} icon={4} top={5} role={6} sup={7} rect={8} title='{9}'" -f `
        $W.Class, $W.Process, $W.Pid, $W.Visible, $W.Iconic, $W.Topmost, $role, $W.Suppressed, $size, $W.Title)
}

function Get-IceProcessIds {
    $names = @('IceShell', 'IceMinimizeHost64', 'IceMinimizeHost32')
    $pids = @()
    foreach ($name in $names) {
        $pids += @(Get-Process -Name $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Id })
    }
    return @($pids | Select-Object -Unique)
}

function Get-DockState([object[]]$Snapshot) {
    $icons = @($Snapshot | Where-Object { $_.Class -eq 'LumeNativeDesktopDock' })
    $bars = @($Snapshot | Where-Object { $_.Class -eq 'LumeNativeDesktopDockBar' })
    $all = @($icons + $bars)
    $visible = @($all | Where-Object { $_.Visible })
    $visibleNotTopmost = @($visible | Where-Object { -not $_.Topmost })
    $suppressed = @($all | Where-Object { $_.Suppressed })
    $visibleSuppressed = @($visible | Where-Object { $_.Suppressed })
    return [pscustomobject]@{
        Icons = $icons
        Bars = $bars
        All = $all
        AnyVisible = ($visible.Count -gt 0)
        AllVisible = ($icons.Count -gt 0 -and $bars.Count -gt 0 -and $visible.Count -eq $all.Count)
        AllHiddenOrSuppressed = ($all.Count -gt 0 -and $visible.Count -eq 0 -and $suppressed.Count -eq $all.Count)
        AllSuppressed = ($all.Count -gt 0 -and $suppressed.Count -eq $all.Count)
        AllTopmost = ($all.Count -gt 0 -and @($all | Where-Object { -not $_.Topmost }).Count -eq 0)
        VisibleTopmost = ($visible.Count -gt 0 -and $visibleNotTopmost.Count -eq 0)
        VisibleSuppressed = $visibleSuppressed
        VisibleCount = $visible.Count
        TotalCount = $all.Count
    }
}

function Show-WindowTable([object[]]$Windows, [string]$Heading) {
    Write-ReportLine ""
    Write-ReportLine $Heading DarkCyan
    if (-not $Windows -or $Windows.Count -eq 0) {
        Write-ReportLine "  (none)"
        return
    }
    foreach ($w in ($Windows | Sort-Object Class, Visible, Title)) {
        Write-ReportLine ("  " + (Format-Window $w))
    }
}

function Invoke-Audit {
    Write-ReportLine ""
    Write-ReportLine "=== Ice window-layer / focus audit ===" Cyan

    $ice = Get-Process -Name IceShell -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $ice) {
        Add-Check 'IceShell process' $false 'IceShell.exe is not running'
        return
    }
    Add-Check 'IceShell process' $true ("pid={0} path={1}" -f $ice.Id, $ice.Path)

    $icePids = @(Get-IceProcessIds)
    $snap = @([IceFocusVerifyNative]::AllWindows())
    $iceWindows = @($snap | Where-Object { $icePids -contains [int]$_.Pid })
    $visibleIce = @($iceWindows | Where-Object { $_.Visible })

    $roles = @($iceWindows | Where-Object { $_.Role -ge 1 -and $_.Role -le 5 })
    $visibleRegistered = @($visibleIce | Where-Object { $_.Role -ge 1 -and $_.Role -le 5 })
    Add-Check 'Registered Ice windows' ($roles.Count -gt 0) ("total={0}, visible={1}" -f $roles.Count, $visibleRegistered.Count)

    $dock = Get-DockState $snap
    Add-Check 'Dock pair present' ($dock.Icons.Count -gt 0 -and $dock.Bars.Count -gt 0) `
        ("icons={0}, bars={1}, visible={2}" -f $dock.Icons.Count, $dock.Bars.Count, $dock.VisibleCount)

    $dockRoleOk = $true
    foreach ($w in $dock.All) {
        if ($w.Role -ne 1) { $dockRoleOk = $false }
    }
    Add-Check 'Dock registered as Desktop' $dockRoleOk `
        (($dock.All | ForEach-Object { "{0}:{1}" -f $_.Class, (Get-RoleName $_.Role) }) -join ', ')

    if ($dock.VisibleCount -eq 0) {
        Add-Check 'Dock visibility state' $dock.AllHiddenOrSuppressed `
            'Dock currently hidden (fullscreen protection or disabled); run from normal desktop for dock visibility checks' WARN
    } elseif ($dock.AllVisible) {
        Add-Check 'Dock pair visibility' $true 'Dock icons and bar are both visible'
    } else {
        Add-Check 'Dock pair visibility' $false ("icons visible={0}, bars visible={1}" -f `
            @($dock.Icons | Where-Object { $_.Visible }).Count, @($dock.Bars | Where-Object { $_.Visible }).Count)
    }
    Add-Check 'Suppressed Dock windows are hidden' ($dock.VisibleSuppressed.Count -eq 0) `
        ("visible+suppressed={0}" -f $dock.VisibleSuppressed.Count)

    # Visible IceShell top-level windows that intentionally do not carry
    # LumeLayerRole, each with the mechanism that owns its visibility.
    $knownSelfManagedVisible = @{
        'LumeSharedMaterialSurfaceV1' = 'material companion, follows GlassSurfaceOwnerProp'
        'IceWidgetDisplaySurface' = 'widget display companion, hidden with its owner'
        'Lume.Remake.SettingsShell' = 'settings window, own lifecycle'
        'Lume.Remake.ChoiceMenu.v1' = 'settings dropdown, owned by SettingsShell'
        'LumeWeatherEffectOverlay' = 'per-monitor wallpaper effect, self-checks fullscreen'
    }
    $orphanClasses = @()
    $knownUnregistered = @()
    foreach ($w in $visibleIce) {
        if ($w.Role -ge 1 -and $w.Role -le 5) { continue }
        # Transparent 1x1 owner helpers (for example the shell context-menu
        # owner parked off-screen) are never an overlay surface.
        if ((($w.Right - $w.Left) -le 2) -and (($w.Bottom - $w.Top) -le 2)) {
            $knownUnregistered += ("{0}(1px helper)" -f $w.Class)
            continue
        }
        if ($knownSelfManagedVisible.ContainsKey($w.Class)) {
            $knownUnregistered += ("{0}({1})" -f $w.Class, $knownSelfManagedVisible[$w.Class])
            continue
        }
        if ($w.Class -like 'Lume*' -or $w.Class -like 'Ice*') {
            $orphanClasses += $w.Class
        } else {
            $knownUnregistered += $w.Class
        }
    }
    Add-Check 'No unregistered visible Ice overlays' ($orphanClasses.Count -eq 0) `
        $(if ($orphanClasses.Count -eq 0) { 'none' } else { (($orphanClasses | Select-Object -Unique) -join ', ') })
    if ($knownUnregistered.Count -gt 0) {
        Write-ReportLine ("[INFO] visible unregistered helpers/self-managed windows: " + (($knownUnregistered | Select-Object -Unique) -join ', ')) DarkGray
    }

    $badSuppressed = @($visibleIce | Where-Object { $_.Suppressed })
    Add-Check 'No visible+suppressed Ice windows' ($badSuppressed.Count -eq 0) `
        (($badSuppressed | ForEach-Object { $_.Class }) -join ', ')

    $showHidden = $true
    $interesting = @($iceWindows | Where-Object {
        $_.Visible -or ($_.Role -ge 1 -and $_.Role -le 5)
    })
    Show-WindowTable $interesting 'Ice windows (visible or registered):'

    $fg = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
    $fgIce = $icePids -contains [int]$fg.Pid
    Add-Check 'Foreground window readable' ($fg.Hwnd -ne 0) (Format-Window $fg) WARN
    if ($fgIce) {
        $fgHealthy = $fg.Visible -and (-not $fg.Iconic) -and (-not $fg.Suppressed)
        Add-Check 'Foreground IceShell window is visible/healthy' $fgHealthy (Format-Window $fg)
    } else {
        Add-Check 'Foreground IceShell window is visible/healthy' $true ("foreground is external: " + (Format-Window $fg))
    }

    Write-ReportLine ""
    Write-ReportLine ("Visible Ice windows: {0}; registered: {1}; foreground: {2}" -f `
        $visibleIce.Count, $visibleRegistered.Count, (Format-Window $fg))
}

function Invoke-HotkeyTest {
    Write-ReportLine ""
    Write-ReportLine "=== Automated focus lifecycle tests ===" Cyan
    Write-ReportLine "This briefly sends Win+Insert and Win+D and flashes a synthetic fullscreen window." DarkYellow
    Write-ReportLine "Do not type or click during the test." DarkYellow

    $ice = Get-Process -Name IceShell -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $ice) {
        Add-Check 'IceShell process' $false 'IceShell.exe is not running'
        return
    }
    $icePids = @(Get-IceProcessIds)
    $initialFg = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
    $dock0 = Get-DockState @([IceFocusVerifyNative]::AllWindows())

    # --- 1. Normal desktop: Win+Insert summon / dismiss -------------------
    if ($dock0.AllVisible) {
        $fg0 = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
        Write-ReportLine ("[test] normal desktop Win+Insert; baseline=" + (Format-Window $fg0)) DarkGray
        [IceFocusVerifyNative]::SendWinChord($VK_INSERT, $true)
        Start-Sleep -Milliseconds 750
        $snap1 = @([IceFocusVerifyNative]::AllWindows())
        $dock1 = Get-DockState $snap1
        $fg1 = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
        Add-Check 'Win+Insert normal: Dock visible' $dock1.AllVisible `
            ("icons visible={0}, bars visible={1}" -f @($dock1.Icons | Where-Object { $_.Visible }).Count, @($dock1.Bars | Where-Object { $_.Visible }).Count)
        Add-Check 'Win+Insert normal: Dock topmost' $dock1.VisibleTopmost `
            ("visible={0}, topmost={1}" -f $dock1.VisibleCount, $dock1.VisibleTopmost)
        Add-Check 'Win+Insert normal: foreground not disturbed' ($fg1.Hwnd -eq $fg0.Hwnd) `
            ("before={0} after={1}" -f (Format-Window $fg0), (Format-Window $fg1)) WARN

        [IceFocusVerifyNative]::SendWinChord($VK_INSERT, $true)
        Start-Sleep -Milliseconds 800
        $snap2 = @([IceFocusVerifyNative]::AllWindows())
        $dock2 = Get-DockState $snap2
        $fg2 = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
        if ($dock0.AllTopmost -or $dock0.AllSuppressed) {
            Add-Skip 'Win+Insert normal dismiss: topmost restored' 'Dock was already topmost/suppressed before test'
        } else {
            Add-Check 'Win+Insert normal dismiss: topmost restored' (-not $dock2.VisibleTopmost) `
                ("visible={0}, topmost={1}" -f $dock2.VisibleCount, $dock2.VisibleTopmost)
        }
        Add-Check 'Win+Insert normal dismiss: foreground unchanged' ($fg2.Hwnd -eq $fg0.Hwnd) `
            ("before={0} after={1}" -f (Format-Window $fg0), (Format-Window $fg2)) WARN
        Add-Check 'Win+Insert normal dismiss: Dock visible' $dock2.AllVisible `
            ("icons visible={0}, bars visible={1}" -f @($dock2.Icons | Where-Object { $_.Visible }).Count, @($dock2.Bars | Where-Object { $_.Visible }).Count)
    } else {
        Add-Skip 'Win+Insert normal desktop' 'Dock is not fully visible at start; close fullscreen apps first'
    }

    # --- 2. Fullscreen overlay: Win+Insert takes/returns foreground --------
    $probe = [IntPtr]::Zero
    $summonedOverFullscreen = $false
    $desktopShownOverFullscreen = $false
    try {
        $probe = [IceFocusVerifyNative]::CreateFullscreenProbe()
        if ($probe -eq [IntPtr]::Zero) {
            Add-Check 'Fullscreen probe window' $false 'CreateWindowExW failed'
        } else {
            Start-Sleep -Milliseconds 900
            $fgProbe = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
            if ($fgProbe.Hwnd -ne $probe.ToInt64()) {
                Add-Check 'Fullscreen probe foreground' $false ("expected={0} actual={1}" -f $probe.ToInt64(), (Format-Window $fgProbe)) 'FAIL'
            } else {
                Add-Check 'Fullscreen probe foreground' $true (Format-Window $fgProbe)
                $dockProtected = Get-DockState @([IceFocusVerifyNative]::AllWindows())
                $protected = (-not $dockProtected.AnyVisible) -and $dockProtected.AllSuppressed
                if (-not $protected) {
                    Add-Skip 'Fullscreen hides Dock' ("Dock visible={0}, suppressed={1}/{2} (hide-fullscreen preference or detection not active)" -f `
                        $dockProtected.VisibleCount, @($dockProtected.All | Where-Object { $_.Suppressed }).Count, $dockProtected.TotalCount)
                } else {
                    Add-Check 'Fullscreen hides Dock' $true 'Dock hidden and suppressed by window_layer'

                    [IceFocusVerifyNative]::SendWinChord($VK_INSERT, $true)
                    Start-Sleep -Milliseconds 750
                    $summonedOverFullscreen = $true
                    $dockSummon = Get-DockState @([IceFocusVerifyNative]::AllWindows())
                    $fgSummon = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
                    Add-Check 'Fullscreen Win+Insert: Dock visible' $dockSummon.AllVisible `
                        ("icons visible={0}, bars visible={1}" -f @($dockSummon.Icons | Where-Object { $_.Visible }).Count, @($dockSummon.Bars | Where-Object { $_.Visible }).Count)
                    Add-Check 'Fullscreen Win+Insert: Dock topmost' $dockSummon.VisibleTopmost `
                        ("visible={0}, topmost={1}" -f $dockSummon.VisibleCount, $dockSummon.VisibleTopmost)
                    Add-Check 'Fullscreen Win+Insert: Dock owns foreground' `
                        (($icePids -contains [int]$fgSummon.Pid) -and $fgSummon.Visible -and $fgSummon.Class -like 'LumeNativeDesktopDock*') `
                        (Format-Window $fgSummon)

                    [IceFocusVerifyNative]::SendWinChord($VK_INSERT, $true)
                    Start-Sleep -Milliseconds 850
                    $summonedOverFullscreen = $false
                    $dockReturn = Get-DockState @([IceFocusVerifyNative]::AllWindows())
                    $fgReturn = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
                    Add-Check 'Fullscreen Win+Insert dismiss: foreground returned to fullscreen app' `
                        ($fgReturn.Hwnd -eq $probe.ToInt64()) `
                        ("expected={0} actual={1}" -f $probe.ToInt64(), (Format-Window $fgReturn))
                    Add-Check 'Fullscreen Win+Insert dismiss: Dock hidden again' `
                        ((-not $dockReturn.AnyVisible) -and $dockReturn.AllSuppressed) `
                        ("visible={0}, suppressed={1}/{2}" -f $dockReturn.VisibleCount, @($dockReturn.All | Where-Object { $_.Suppressed }).Count, $dockReturn.TotalCount)

                    # Win+D from the fullscreen app must revive the desktop family
                    # without a hidden IceShell window holding foreground.
                    Write-ReportLine ("[test] fullscreen Win+D round-trip") DarkGray
                    [IceFocusVerifyNative]::SendWinChord($VK_D, $false)
                    $desktopShownOverFullscreen = $true
                    Start-Sleep -Milliseconds 950
                    $dockFD1 = Get-DockState @([IceFocusVerifyNative]::AllWindows())
                    $fgFD1 = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
                    Add-Check 'Fullscreen Win+D: Dock visible on desktop' $dockFD1.AllVisible `
                        ("icons visible={0}, bars visible={1}" -f @($dockFD1.Icons | Where-Object { $_.Visible }).Count, @($dockFD1.Bars | Where-Object { $_.Visible }).Count)
                    $fgFD1BadIce = ($icePids -contains [int]$fgFD1.Pid) -and ((-not $fgFD1.Visible) -or $fgFD1.Iconic -or $fgFD1.Suppressed)
                    Add-Check 'Fullscreen Win+D: no hidden IceShell foreground' (-not $fgFD1BadIce) (Format-Window $fgFD1)

                    [IceFocusVerifyNative]::SendWinChord($VK_D, $false)
                    $desktopShownOverFullscreen = $false
                    Start-Sleep -Milliseconds 950
                    $dockFD2 = Get-DockState @([IceFocusVerifyNative]::AllWindows())
                    $fgFD2 = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
                    Add-Check 'Fullscreen Win+D round-trip: Dock hidden again' `
                        ((-not $dockFD2.AnyVisible) -and $dockFD2.AllSuppressed) `
                        ("visible={0}, suppressed={1}/{2}" -f $dockFD2.VisibleCount, @($dockFD2.All | Where-Object { $_.Suppressed }).Count, $dockFD2.TotalCount)
                    Add-Check 'Fullscreen Win+D round-trip: fullscreen app foreground restored' `
                        ($fgFD2.Hwnd -eq $probe.ToInt64()) `
                        ("expected={0} actual={1}" -f $probe.ToInt64(), (Format-Window $fgFD2))

                    # Summon the Dock over the fullscreen app, then press Win+D.
                    # This is the overlap/flash path: the summoned Dock must hand
                    # over to the desktop cleanly and hide again on return.
                    Write-ReportLine ("[test] fullscreen Win+Insert summon -> Win+D") DarkGray
                    [IceFocusVerifyNative]::SendWinChord($VK_INSERT, $true)
                    Start-Sleep -Milliseconds 800
                    $summonedOverFullscreen = $true
                    $dockMX0 = Get-DockState @([IceFocusVerifyNative]::AllWindows())
                    Add-Check 'Summon then Win+D: Dock visible before Win+D' $dockMX0.AllVisible `
                        ("icons visible={0}, bars visible={1}" -f @($dockMX0.Icons | Where-Object { $_.Visible }).Count, @($dockMX0.Bars | Where-Object { $_.Visible }).Count)
                    [IceFocusVerifyNative]::SendWinChord($VK_D, $false)
                    $desktopShownOverFullscreen = $true
                    Start-Sleep -Milliseconds 950
                    $dockMX1 = Get-DockState @([IceFocusVerifyNative]::AllWindows())
                    $fgMX1 = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
                    Add-Check 'Summon then Win+D: Dock visible on desktop' $dockMX1.AllVisible `
                        ("icons visible={0}, bars visible={1}, topmost={2}" -f @($dockMX1.Icons | Where-Object { $_.Visible }).Count, @($dockMX1.Bars | Where-Object { $_.Visible }).Count, $dockMX1.VisibleTopmost)
                    Add-Check 'Summon then Win+D: no visible+suppressed Dock' ($dockMX1.VisibleSuppressed.Count -eq 0) `
                        ("visible+suppressed={0}" -f $dockMX1.VisibleSuppressed.Count)
                    $fgMX1BadIce = ($icePids -contains [int]$fgMX1.Pid) -and ((-not $fgMX1.Visible) -or $fgMX1.Iconic -or $fgMX1.Suppressed)
                    Add-Check 'Summon then Win+D: no hidden IceShell foreground' (-not $fgMX1BadIce) (Format-Window $fgMX1)
                    [IceFocusVerifyNative]::SendWinChord($VK_D, $false)
                    $desktopShownOverFullscreen = $false
                    Start-Sleep -Milliseconds 950
                    $dockMX2 = Get-DockState @([IceFocusVerifyNative]::AllWindows())
                    $fgMX2 = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
                    Add-Check 'Summon then Win+D second press: Dock stays visible and non-topmost' `
                        ($dockMX2.AllVisible -and (-not $dockMX2.VisibleTopmost) -and $dockMX2.VisibleSuppressed.Count -eq 0) `
                        ("visible={0}, topmost={1}, visible+suppressed={2}" -f $dockMX2.VisibleCount, $dockMX2.VisibleTopmost, $dockMX2.VisibleSuppressed.Count)
                    $fgMX2BadIce = ($icePids -contains [int]$fgMX2.Pid) -and ((-not $fgMX2.Visible) -or $fgMX2.Iconic -or $fgMX2.Suppressed)
                    Add-Check 'Summon then Win+D second press: no hidden IceShell foreground' (-not $fgMX2BadIce) (Format-Window $fgMX2)
                    # After the second Win+D Windows returns to the normal desktop/app
                    # stack; the synthetic toolwindow probe is not an ordinary restore
                    # target, so do not assert that it is foreground again.
                    $summonedOverFullscreen = $false
                }
            }
        }
    } finally {
        if ($desktopShownOverFullscreen) {
            try {
                [IceFocusVerifyNative]::SendWinChord($VK_D, $false)
                Start-Sleep -Milliseconds 700
            } catch {}
        }
        if ($summonedOverFullscreen) {
            try {
                [IceFocusVerifyNative]::SendWinChord($VK_INSERT, $true)
                Start-Sleep -Milliseconds 600
            } catch {}
        }
        if ($probe -ne [IntPtr]::Zero) {
            [void][IceFocusVerifyNative]::DestroyWindow($probe)
            $probe = [IntPtr]::Zero
            Start-Sleep -Milliseconds 900
        }
    }

    if ($dock0.AllVisible) {
        $dockAfterProbe = Get-DockState @([IceFocusVerifyNative]::AllWindows())
        Add-Check 'Dock restored after fullscreen probe closes' $dockAfterProbe.AllVisible `
            ("icons visible={0}, bars visible={1}" -f @($dockAfterProbe.Icons | Where-Object { $_.Visible }).Count, @($dockAfterProbe.Bars | Where-Object { $_.Visible }).Count) WARN
    }

    # --- 3. Win+D desktop round-trip --------------------------------------
    $desktopShown = $false
    try {
        $fgD0 = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
        Write-ReportLine ("[test] Win+D round-trip; baseline=" + (Format-Window $fgD0)) DarkGray
        [IceFocusVerifyNative]::SendWinChord($VK_D, $false)
        $desktopShown = $true
        Start-Sleep -Milliseconds 900
        $snapD1 = @([IceFocusVerifyNative]::AllWindows())
        $dockD1 = Get-DockState $snapD1
        $fgD1 = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
        Add-Check 'Win+D: Dock visible on desktop' $dockD1.AllVisible `
            ("icons visible={0}, bars visible={1}" -f @($dockD1.Icons | Where-Object { $_.Visible }).Count, @($dockD1.Bars | Where-Object { $_.Visible }).Count)
        $fgD1BadIce = ($icePids -contains [int]$fgD1.Pid) -and ((-not $fgD1.Visible) -or $fgD1.Iconic -or $fgD1.Suppressed)
        Add-Check 'Win+D: no hidden IceShell foreground' (-not $fgD1BadIce) (Format-Window $fgD1)

        [IceFocusVerifyNative]::SendWinChord($VK_D, $false)
        $desktopShown = $false
        Start-Sleep -Milliseconds 900
        $snapD2 = @([IceFocusVerifyNative]::AllWindows())
        $dockD2 = Get-DockState $snapD2
        $fgD2 = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
        Add-Check 'Win+D round-trip: Dock still visible' $dockD2.AllVisible `
            ("icons visible={0}, bars visible={1}" -f @($dockD2.Icons | Where-Object { $_.Visible }).Count, @($dockD2.Bars | Where-Object { $_.Visible }).Count)
        $fgRestored = ($fgD2.Hwnd -eq $fgD0.Hwnd) -or ($fgD2.Pid -eq $fgD0.Pid -and $fgD2.Class -eq $fgD0.Class -and $fgD2.Pid -ne 0)
        Add-Check 'Win+D round-trip: foreground restored' $fgRestored `
            ("before={0} after={1}" -f (Format-Window $fgD0), (Format-Window $fgD2))
    } finally {
        if ($desktopShown) {
            try {
                [IceFocusVerifyNative]::SendWinChord($VK_D, $false)
                Start-Sleep -Milliseconds 800
            } catch {}
        }
        if ($initialFg.Hwnd -ne 0 -and [IceFocusVerifyNative]::IsWindow([IntPtr]$initialFg.Hwnd)) {
            [void][IceFocusVerifyNative]::ForceForeground([IntPtr]$initialFg.Hwnd)
        }
    }
}

function Invoke-Watch {
    Write-ReportLine ""
    Write-ReportLine "=== Foreground watch mode ===" Cyan
    Write-ReportLine ("Recording foreground/window transitions for {0} seconds. Switch to Ice and exercise the panels now." -f $Seconds) DarkYellow
    $logPath = Join-Path $env:TEMP ("ice-focus-watch-{0}.log" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))
    $writer = [System.IO.StreamWriter]::new($logPath, $false, [System.Text.Encoding]::UTF8)
    $icePids = @(Get-IceProcessIds)
    $lastFg = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
    $badForegroundSeen = [System.Collections.Generic.HashSet[long]]::new()
    $violations = 0
    $lastDispatch = [DateTime]::UtcNow
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    try {
        $writer.WriteLine(("watch started pid={0} icePids={1}" -f $PID, ($icePids -join ',')))
        while ($sw.Elapsed.TotalSeconds -lt $Seconds) {
            $now = [DateTime]::UtcNow
            if (($now - $lastDispatch).TotalMilliseconds -lt 90) {
                Start-Sleep -Milliseconds 20
                continue
            }
            $lastDispatch = $now
            $fg = [IceFocusVerifyNative]::Info([IceFocusVerifyNative]::GetForegroundWindow())
            $stamp = "{0:mm\:ss\.fff}" -f $sw.Elapsed
            if ($fg.Hwnd -ne $lastFg.Hwnd) {
                $line = "[{0}] FG  {1}  ->  {2}" -f $stamp, (Format-Window $lastFg), (Format-Window $fg)
                $writer.WriteLine($line)
                $writer.Flush()
                $lastIce = $icePids -contains [int]$lastFg.Pid
                if ($lastIce -and $fg.Hwnd -eq 0) {
                    $writer.WriteLine("  !! threshold: foreground returned to NULL after IceShell")
                    $violations++
                }
                $lastFg = $fg
            }
            $fgIce = $icePids -contains [int]$fg.Pid
            if ($fgIce -and ((-not $fg.Visible) -or $fg.Iconic -or $fg.Suppressed)) {
                if ($badForegroundSeen.Add($fg.Hwnd)) {
                    $writer.WriteLine(("[{0}] !! violation: IceShell foreground is invisible/iconic/suppressed: {1}" -f $stamp, (Format-Window $fg)))
                    $writer.Flush()
                    $violations++
                }
            }
        }
    } finally {
        $writer.WriteLine(("watch finished elapsed={0:n1}s violations={1}" -f $sw.Elapsed.TotalSeconds, $violations))
        $writer.Close()
    }
    Add-Check 'Watch observations' ($violations -eq 0) ("violations={0}; log={1}" -f $violations, $logPath) WARN
    Write-ReportLine ("Watch log: {0}" -f $logPath) Cyan
}

function Show-Summary {
    $pass = @($script:checks | Where-Object { $_.Status -eq 'PASS' }).Count
    $fail = @($script:checks | Where-Object { $_.Status -eq 'FAIL' }).Count
    $warn = @($script:checks | Where-Object { $_.Status -eq 'WARN' }).Count
    $skip = @($script:checks | Where-Object { $_.Status -eq 'SKIP' }).Count
    Write-ReportLine ""
    Write-ReportLine ("=== Summary: PASS={0} FAIL={1} WARN={2} SKIP={3} ===" -f $pass, $fail, $warn, $skip) $(if ($fail -gt 0) { 'Red' } else { 'Green' })
}

$stampName = Get-Date -Format 'yyyyMMdd-HHmmss'
$reportPath = Join-Path $env:TEMP ("ice-focus-verify-{0}-{1}.txt" -f $Mode.ToLower(), $stampName)
Write-ReportLine ("Ice focus verification ({0}) at {1}" -f $Mode, (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')) Cyan

try {
    switch ($Mode) {
        'Audit' { Invoke-Audit }
        'Hotkey' { Invoke-HotkeyTest }
        'Watch' { Invoke-Watch }
        'All' {
            Invoke-Audit
            Invoke-HotkeyTest
        }
    }
    Show-Summary
} catch {
    Write-ReportLine ("[ERROR] " + $_.Exception.Message) Red
    Write-ReportLine ($_.ScriptStackTrace) DarkGray
    $script:checks.Add([pscustomobject]@{ Name = 'Script execution'; Status = 'FAIL'; Detail = $_.Exception.Message }) | Out-Null
    Show-Summary
} finally {
    try {
        $script:lines | Set-Content -LiteralPath $reportPath -Encoding UTF8
        Write-Host ("Report: {0}" -f $reportPath) -ForegroundColor Cyan
    } catch {}
}

if (@($script:checks | Where-Object { $_.Status -eq 'FAIL' }).Count -gt 0) { exit 1 } else { exit 0 }
