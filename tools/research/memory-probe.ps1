# Memory of the examples of two builds on this machine (research; see README.md beside it).
# Private WS is Task Manager's "Memory" column; Commit is its "Commit size"; WS counts shared pages (DLLs) too.
param([string]$Before, [string]$After, [string]$Out, [int]$Settle = 3, [int]$Runs = 3)
$ErrorActionPreference = 'Stop'
$log = [System.Collections.Generic.List[string]]::new()
function Say($s) { Write-Host $s; $log.Add($s) }
function Probe([string]$Example, [string]$Label, [string]$Dir) {
  $rows = @()
  foreach ($r in 1..$Runs) {
    $err = "$env:RUNNER_TEMP\probe-err.txt"
    $p = Start-Process -FilePath "$Dir/funkgui_example_$Example.exe" -ArgumentList '--hidden' -PassThru `
           -RedirectStandardError $err -RedirectStandardOutput "$env:RUNNER_TEMP\probe-out.txt"
    Start-Sleep -Seconds $Settle
    $p.Refresh()
    if ($p.HasExited) { Say "| $Example | $Label | exited $($p.ExitCode) |"; Get-Content $err | Select-Object -First 5 | ForEach-Object { Say $_ }; return }
    $c = Get-CimInstance Win32_PerfRawData_PerfProc_Process -Filter "IDProcess=$($p.Id)"
    $rows += [pscustomobject]@{ P = $c.WorkingSetPrivate / 1MB; W = $p.WorkingSet64 / 1MB; C = $p.PrivateMemorySize64 / 1MB; K = $p.PeakWorkingSet64 / 1MB }
    Stop-Process -Id $p.Id -Force
    $p.WaitForExit()
  }
  $m = { param($n) ($rows | Sort-Object $n)[[int][math]::Floor(($rows.Count - 1) / 2)].$n }
  Say ('| {0} | {1} | {2:N1} | {3:N1} | {4:N1} | {5:N1} |' -f $Example, $Label, (& $m P), (& $m W), (& $m C), (& $m K))
}
Say (Get-CimInstance Win32_VideoController | ForEach-Object { "adapter: $($_.Name)" } | Out-String).Trim()
Say '| example | build | private WS | WS | commit | peak WS |'
Say '|---|---|---|---|---|---|'
foreach ($exe in Get-ChildItem "$After/funkgui_example_*.exe") {
  $n = $exe.BaseName -replace '^funkgui_example_', ''
  Probe $n 'before' $Before
  Probe $n 'after' $After
}
$log | Set-Content $Out
if ($env:GITHUB_STEP_SUMMARY) { $log | Add-Content $env:GITHUB_STEP_SUMMARY }
