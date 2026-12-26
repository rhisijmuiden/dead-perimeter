# Installs the built installer silently, starts the installed game headless, installs again over it,
# updates it while it runs, and uninstalls. Meant for a throwaway CI machine: it removes an installed Dead Perimeter.
param([Parameter(Mandatory)][string]$Setup, [Parameter(Mandatory)][string]$Version)
$ErrorActionPreference = 'Stop'
$dir = Join-Path $env:LOCALAPPDATA 'Programs\Dead Perimeter'
$log = Join-Path $env:APPDATA 'Godot\app_userdata\Dead Perimeter\logs\godot.log'

function Run([string]$Exe, [string[]]$Arguments, [int]$Seconds) {
    $p = Start-Process -FilePath $Exe -ArgumentList $Arguments -PassThru
    $null = $p.Handle  # without this ExitCode stays empty
    if (-not $p.WaitForExit($Seconds * 1000)) { $p.Kill(); throw "$Exe did not finish in $Seconds s" }
    if ($p.ExitCode -ne 0) { throw "$Exe exited with $($p.ExitCode)" }
}

foreach ($round in 'first install', 'install over it') {
    Write-Host "== $round"
    Run $Setup @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART') 180
    $info = Get-Content (Join-Path $dir 'build_info.json') -Raw | ConvertFrom-Json
    if ($info.version -ne $Version) { throw "installed $($info.version), expected $Version" }
}

Write-Host '== start the installed game'
Run (Join-Path $dir 'DeadPerimeter.exe') @('--headless', '--quit-after', '120') 120
$text = Get-Content $log -Raw
Write-Host $text
if ($text -notmatch 'Godot Engine') { throw 'the game wrote no log' }
if ($text -match 'SCRIPT ERROR|GDExtension|dynamic library|Parse Error') { throw 'the installed game reported errors' }

# What the in-game updater does, in the worst case: the game is still open when the installer starts.
Write-Host '== update a running game'
$old = Start-Process (Join-Path $dir 'DeadPerimeter.exe') -ArgumentList '--headless' -PassThru
Start-Sleep 3
if ($old.HasExited) { throw 'the game did not keep running' }
Run $Setup @('/SILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/relaunch=1') 180
if (-not $old.HasExited) { throw 'the installer left the old game running' }
$new = $null
for ($i = 0; $i -lt 50 -and -not $new; $i++) {
    $new = Get-Process DeadPerimeter -ErrorAction SilentlyContinue
    if (-not $new) { Start-Sleep -Milliseconds 200 }
}
if (-not $new) { throw 'the installer did not start the game again' }
Write-Host "game started again, process $($new.Id)"
$new | Stop-Process -Force
$new | Wait-Process -Timeout 20 -ErrorAction SilentlyContinue

Write-Host '== uninstall'
Run (Join-Path $dir 'unins000.exe') @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART') 120
# The uninstaller finishes from a temporary copy, so give it a moment.
for ($i = 0; $i -lt 30 -and (Test-Path (Join-Path $dir 'DeadPerimeter.exe')); $i++) { Start-Sleep 1 }
if (Test-Path (Join-Path $dir 'DeadPerimeter.exe')) { throw 'the game is still there after uninstalling' }
Write-Host 'INSTALLER TEST OK'
