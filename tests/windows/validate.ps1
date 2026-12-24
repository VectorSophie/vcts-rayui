<#
Windows desktop validation for RayUI and the A3V desktop app. Run it on a real desktop (not over RDP: RDP changes the
GPU, DPI and IME paths), from a Developer PowerShell for Visual Studio so CMake finds MSVC:

  powershell -ExecutionPolicy Bypass -File tests\windows\validate.ps1 [-A3vDesktop <path\to\a3v-desktop.exe>]
             [-SkipBuild] [-IdleSeconds 30] [-LongMinutes 0] [-Manual]

Automated (about 10 minutes):
  1. Build (Release) and run the headless test suites and the GPU comparison test.
  2. For the bare raylib baseline (60 fps loop and event waiting), RayUI hello, the gallery and, if given, the A3V
     desktop app: time to first visible window (cold, then warm), working set, private bytes, dedicated GPU memory
     (GPU Process Memory counter), idle CPU over -IdleSeconds (TotalProcessorTime and QueryProcessCycleTime), and CPU
     while the pointer sweeps the window.
  3. 20 open/close cycles of the A3V desktop app: start time and memory of each run.
  4. Tray: start the status popup example, restart Explorer, check the icon's window is still registered.
  5. -LongMinutes N: private bytes of the A3V desktop app sampled every minute (growth check).
-Manual then asks you to check what needs a person (keyboard, Korean and Japanese input, mixed-DPI monitors, monitor
changes, sleep and resume, theme change) and records each answer.

Results go to .dev\validate\<time>\: results.json, results.md and the screenshots. Nothing outside that folder is
changed except that Explorer is restarted once (step 4).
#>
param(
    [string]$A3vDesktop,
    [switch]$SkipBuild,
    [int]$IdleSeconds = 30,
    [int]$LongMinutes = 0,
    [switch]$Manual
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$out = Join-Path $root ".dev\validate\$stamp"
New-Item -ItemType Directory -Force -Path $out | Out-Null
$build = Join-Path $root 'build-win'
$results = [ordered]@{ machine = @{}; tests = @{}; programs = @(); cycles = @(); tray = @{}; long = @(); manual = [ordered]@{} }

Add-Type -Namespace RuiVal -Name Native -MemberDefinition @'
[DllImport("kernel32.dll")] public static extern bool QueryProcessCycleTime(System.IntPtr h, out ulong cycles);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern bool GetWindowRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool IsWindowVisible(System.IntPtr h);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr h);
[DllImport("user32.dll")] public static extern System.IntPtr FindWindowW(string cls, string title);
[DllImport("user32.dll")] public static extern uint GetDpiForSystem();
public struct RECT { public int Left, Top, Right, Bottom; }
'@

function Note($s) { Write-Host "== $s" -ForegroundColor Cyan }

# ---- machine ------------------------------------------------------------------------------------------------------
$os = Get-CimInstance Win32_OperatingSystem
$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$gpu = Get-CimInstance Win32_VideoController | ForEach-Object { "$($_.Name) ($($_.DriverVersion))" }
$mon = Get-CimInstance -Namespace root\wmi WmiMonitorBasicDisplayParams -ErrorAction SilentlyContinue | Measure-Object
$results.machine = [ordered]@{
    os = "$($os.Caption) $($os.Version)"; cpu = $cpu.Name; cores = $cpu.NumberOfLogicalProcessors
    ram_gb = [math]::Round($os.TotalVisibleMemorySize / 1MB, 1); gpu = $gpu; monitors = $mon.Count
    system_dpi = [RuiVal.Native]::GetDpiForSystem(); rdp = [bool]$env:SESSIONNAME -and $env:SESSIONNAME -like 'RDP*'
    input_languages = (Get-WinUserLanguageList | ForEach-Object { $_.LanguageTag }) -join ', '
}
if ($results.machine.rdp) { Write-Warning 'Remote Desktop session: GPU, DPI and IME results will not be representative.' }

# ---- 1. build and test ---------------------------------------------------------------------------------------------
if (-not $SkipBuild) {
    Note 'Build (Release)'
    cmake -S $root -B $build -DCMAKE_BUILD_TYPE=Release | Out-File "$out\cmake-configure.log"
    if ($LASTEXITCODE) { throw 'CMake configure failed (see cmake-configure.log)' }
    cmake --build $build --config Release --parallel | Out-File "$out\cmake-build.log"
    if ($LASTEXITCODE) { throw 'Build failed (see cmake-build.log)' }
}
Note 'Tests'
Push-Location $build
ctest -C Release --output-on-failure | Tee-Object -FilePath "$out\ctest.log" | Out-Null
$results.tests.ctest_exit = $LASTEXITCODE
$results.tests.summary = (Select-String -Path "$out\ctest.log" -Pattern 'tests passed').Line
Pop-Location

function Exe($rel) {
    foreach ($c in "$build\$rel.exe", "$build\Release\$rel.exe", "$build\$(Split-Path $rel -Parent)\Release\$(Split-Path $rel -Leaf).exe") {
        if (Test-Path $c) { return (Resolve-Path $c).Path }
    }
    return $null
}

# ---- 2. footprint and CPU -------------------------------------------------------------------------------------------
function GpuMiB($pid_) {
    try {
        $s = (Get-Counter "\GPU Process Memory(pid_${pid_}*)\Dedicated Usage" -ErrorAction Stop).CounterSamples
        return [math]::Round(($s | Measure-Object CookedValue -Sum).Sum / 1MB, 1)
    } catch { return $null }
}

function Measure-Program($name, $exe, $argList, $cwd) {
    if (-not $exe -or -not (Test-Path $exe)) { Write-Warning "$name: not found, skipped"; return $null }
    $starts = @()
    foreach ($run in 'cold', 'warm') {
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $p = Start-Process -FilePath $exe -ArgumentList $argList -WorkingDirectory $cwd -PassThru
        while ($p.MainWindowHandle -eq 0 -or -not [RuiVal.Native]::IsWindowVisible($p.MainWindowHandle)) {
            Start-Sleep -Milliseconds 5; $p.Refresh()
            if ($sw.Elapsed.TotalSeconds -gt 30) { break }
        }
        $starts += [math]::Round($sw.Elapsed.TotalMilliseconds)
        if ($run -eq 'cold') { Start-Sleep 2; Stop-Process -Id $p.Id; $p.WaitForExit(); Start-Sleep 1 }
    }
    Start-Sleep 3; $p.Refresh()
    $ws = [math]::Round($p.WorkingSet64 / 1MB, 1); $priv = [math]::Round($p.PrivateMemorySize64 / 1MB, 1)
    $gpuMem = GpuMiB $p.Id
    $c0 = $p.TotalProcessorTime; $cy0 = [uint64]0; [RuiVal.Native]::QueryProcessCycleTime($p.Handle, [ref]$cy0) | Out-Null
    Start-Sleep $IdleSeconds; $p.Refresh()
    $cy1 = [uint64]0; [RuiVal.Native]::QueryProcessCycleTime($p.Handle, [ref]$cy1) | Out-Null
    $idle = [math]::Round(($p.TotalProcessorTime - $c0).TotalMilliseconds / ($IdleSeconds * 10), 3)
    $idleCycles = [math]::Round(($cy1 - $cy0) / $IdleSeconds / 1e6, 2)
    # pointer sweep inside the window, 60 moves per second for 10 seconds
    $r = New-Object RuiVal.Native+RECT; [RuiVal.Native]::GetWindowRect($p.MainWindowHandle, [ref]$r) | Out-Null
    [RuiVal.Native]::SetForegroundWindow($p.MainWindowHandle) | Out-Null
    $c0 = $p.TotalProcessorTime
    for ($i = 0; $i -lt 600; $i++) {
        $x = $r.Left + 260 + ($i * 13) % [math]::Max(1, ($r.Right - $r.Left - 300))
        $y = $r.Top + 90 + ($i * 7) % [math]::Max(1, ($r.Bottom - $r.Top - 120))
        [RuiVal.Native]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 16
    }
    $p.Refresh(); $active = [math]::Round(($p.TotalProcessorTime - $c0).TotalMilliseconds / 100, 1)
    $p.Refresh(); $peak = [math]::Round($p.PeakWorkingSet64 / 1MB, 1)
    Stop-Process -Id $p.Id; $p.WaitForExit()
    $row = [ordered]@{ name = $name; cold_ms = $starts[0]; warm_ms = $starts[1]; working_set_mib = $ws; private_mib = $priv
        gpu_dedicated_mib = $gpuMem; idle_cpu_pct = $idle; idle_mcycles_per_s = $idleCycles; sweep_cpu_pct = $active; peak_ws_mib = $peak }
    $row | ConvertTo-Json -Compress | Write-Host
    return $row
}

Note 'Footprint and CPU'
$examples = @(
    @('bare raylib, 60 fps loop', (Exe 'bench\bare_raylib'), @('loop'), $root),
    @('bare raylib, event waiting', (Exe 'bench\bare_raylib'), @('wait'), $root),
    @('RayUI hello', (Exe 'examples\hello'), @(), $root),
    @('RayUI gallery', (Exe 'examples\gallery'), @(), $root)
)
if ($A3vDesktop) { $examples += ,@('A3V desktop (Protection)', (Resolve-Path $A3vDesktop).Path, @(), (Get-Location).Path) }
foreach ($e in $examples) { $m = Measure-Program $e[0] $e[1] $e[2] $e[3]; if ($m) { $results.programs += $m } }

# ---- 3. open/close cycles -----------------------------------------------------------------------------------------
if ($A3vDesktop) {
    Note 'A3V desktop: 20 open/close cycles'
    for ($i = 1; $i -le 20; $i++) {
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $p = Start-Process -FilePath $A3vDesktop -PassThru
        while ($p.MainWindowHandle -eq 0) { Start-Sleep -Milliseconds 5; $p.Refresh(); if ($sw.Elapsed.TotalSeconds -gt 30) { break } }
        $t = [math]::Round($sw.Elapsed.TotalMilliseconds); Start-Sleep 1; $p.Refresh()
        $results.cycles += [ordered]@{ run = $i; start_ms = $t; private_mib = [math]::Round($p.PrivateMemorySize64 / 1MB, 1); handles = $p.HandleCount }
        $p.CloseMainWindow() | Out-Null
        if (-not $p.WaitForExit(5000)) { $results.cycles[-1].closed = $false; Stop-Process -Id $p.Id } else { $results.cycles[-1].closed = $true; $results.cycles[-1].exit = $p.ExitCode }
    }
    # screenshots of every page, for review
    & $A3vDesktop --shots "$out\a3v-pages" | Out-Null
}

# ---- 4. tray across an Explorer restart ---------------------------------------------------------------------------
$popup = Exe 'examples\status_popup'
if ($popup) {
    Note 'Tray: Explorer restart'
    $p = Start-Process -FilePath $popup -PassThru; Start-Sleep 3
    $results.tray.started = -not $p.HasExited
    Stop-Process -Name explorer -Force; Start-Sleep 6
    if (-not (Get-Process explorer -ErrorAction SilentlyContinue)) { Start-Process explorer; Start-Sleep 6 }
    $results.tray.alive_after_restart = -not $p.HasExited
    if ($Manual) { $results.tray.icon_back = (Read-Host 'Is the status popup icon back in the notification area? (y/n)') -eq 'y' }
    Stop-Process -Id $p.Id -ErrorAction SilentlyContinue
}

# ---- 5. long run --------------------------------------------------------------------------------------------------
if ($A3vDesktop -and $LongMinutes -gt 0) {
    Note "A3V desktop: $LongMinutes minutes"
    $p = Start-Process -FilePath $A3vDesktop -ArgumentList '--page', 'activity' -PassThru; Start-Sleep 5
    for ($m = 0; $m -le $LongMinutes; $m++) {
        $p.Refresh()
        $results.long += [ordered]@{ minute = $m; private_mib = [math]::Round($p.PrivateMemorySize64 / 1MB, 2); cpu_s = [math]::Round($p.TotalProcessorTime.TotalSeconds, 2); handles = $p.HandleCount }
        if ($m -lt $LongMinutes) { Start-Sleep 60 }
    }
    Stop-Process -Id $p.Id
}

# ---- 6. what needs a person ---------------------------------------------------------------------------------------
if ($Manual) {
    $gallery = Exe 'examples\gallery'; $specimen = Exe 'examples\specimen'
    $checks = [ordered]@{
        keyboard = "Gallery: Tab moves focus with a visible ring, Space/Enter activate, arrows move in lists and segmented controls."
        ime_korean = "Gallery text field, Korean IME (2-beolsik): type 'gksrmf'. The composition shows inside the field, underlined, and commits as 한글; the candidate window (Hanja key) sits at the caret."
        ime_japanese = "Gallery text field, Japanese IME: type 'nihongo' and Space. Clauses are underlined, the converting clause heavier; Enter commits 日本語."
        ime_focus_change = "Start composing Korean, then click another field: the composed syllable stays in the first field and is not typed twice."
        mixed_dpi = "Move the A3V desktop window between monitors with different scaling: text stays sharp and the layout keeps its logical size."
        monitor_change = "Unplug or rearrange a monitor while the window is open: it stays on a visible monitor and keeps drawing."
        minimize_restore = "Minimize and restore the A3V desktop window: content returns at once, nothing is missing."
        sleep_resume = "Put the machine to sleep with the window open, resume: the window draws correctly and the CPU is idle again."
        theme_change = "Switch Windows between light and dark app mode, restart a3v-desktop: it follows the setting."
        tray_menu = "a3v-desktop --tray: the icon's menu opens the window and quits."
        korean_paths = "Put the fonts or the project in a folder with a Korean name: everything still loads."
    }
    Note 'Manual checks (y = as described, n = not, s = skip)'
    if ($gallery) { Start-Process $gallery | Out-Null }
    if ($specimen) { Start-Process $specimen | Out-Null }
    foreach ($k in $checks.Keys) {
        Write-Host "`n[$k] $($checks[$k])"
        $a = Read-Host 'y/n/s'
        $note = if ($a -eq 'n') { Read-Host 'What happened?' } else { '' }
        $results.manual[$k] = [ordered]@{ result = $a; note = $note }
    }
}

# ---- report -------------------------------------------------------------------------------------------------------
$results | ConvertTo-Json -Depth 6 | Out-File "$out\results.json" -Encoding utf8
$md = @("# RayUI Windows validation $stamp", '', "Machine: $($results.machine.os), $($results.machine.cpu), $($results.machine.gpu -join '; '), $($results.machine.monitors) monitor(s), system DPI $($results.machine.system_dpi)", '',
    "Tests: $($results.tests.summary)", '',
    '| Program | Cold ms | Warm ms | Working set MiB | Private MiB | GPU MiB | Idle CPU % | Idle Mcycles/s | Sweep CPU % |', '|---|---|---|---|---|---|---|---|---|')
foreach ($r in $results.programs) { $md += "| $($r.name) | $($r.cold_ms) | $($r.warm_ms) | $($r.working_set_mib) | $($r.private_mib) | $($r.gpu_dedicated_mib) | $($r.idle_cpu_pct) | $($r.idle_mcycles_per_s) | $($r.sweep_cpu_pct) |" }
if ($results.cycles.Count) { $md += '', "Open/close: start $(($results.cycles | Measure-Object start_ms -Minimum -Maximum | ForEach-Object { "$($_.Minimum)-$($_.Maximum)" })) ms, private $(($results.cycles | Measure-Object private_mib -Minimum -Maximum | ForEach-Object { "$($_.Minimum)-$($_.Maximum)" })) MiB, all closed cleanly: $(-not ($results.cycles | Where-Object { -not $_.closed }))" }
if ($results.tray.Count) { $md += '', "Tray: alive after Explorer restart $($results.tray.alive_after_restart), icon back $($results.tray.icon_back)" }
if ($results.long.Count) { $md += '', "Long run: private $($results.long[0].private_mib) -> $($results.long[-1].private_mib) MiB over $LongMinutes min" }
foreach ($k in $results.manual.Keys) { $md += "- $k: $($results.manual[$k].result) $($results.manual[$k].note)" }
$md -join "`n" | Out-File "$out\results.md" -Encoding utf8
Note "Results: $out"
