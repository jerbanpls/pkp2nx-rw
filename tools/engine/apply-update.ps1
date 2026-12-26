# Installs a downloaded PKP2NX Windows zip over the app's folder, after the
# app has closed (the desktop app starts this and quits). The zip was
# checked by the app first (o2n_fetch.py app-update: signed SHA256SUMS).
# What it replaces goes to <root>\.pkp2nx-previous; the portable data
# (bin\data, bin\portable.txt) stays. A failure puts the old files back.
# Then the app starts again, unless -NoStart (tests).
param([int]$AppPid = 0, [Parameter(Mandatory)][string]$Zip, [Parameter(Mandatory)][string]$Root,
      [switch]$NoStart)
$ErrorActionPreference = 'Stop'
# The app starts this in its own folder, bin, and Windows moves no folder that a program runs in.
# PowerShell has a place of its own beside the one of its process.
[Environment]::CurrentDirectory = [IO.Path]::GetTempPath()
Set-Location -LiteralPath ([IO.Path]::GetTempPath())
$log = Join-Path ([IO.Path]::GetTempPath()) 'pkp2nx-update.log'
function Say($m) { Add-Content -LiteralPath $log -Value ("{0} {1}" -f (Get-Date -Format s), $m) }
$new = Join-Path $Root '.pkp2nx-update-new'
$old = Join-Path $Root '.pkp2nx-previous'
$swapped = @()
$dataMoved = @()
$ok = $false
function Tell($m) {
    try {
        Add-Type -AssemblyName System.Windows.Forms
        [void][System.Windows.Forms.MessageBox]::Show($m, 'PKP2NX update')
    } catch { }
}
try {
    if ($AppPid -gt 0) {
        Wait-Process -Id $AppPid -Timeout 120 -ErrorAction SilentlyContinue
        if (Get-Process -Id $AppPid -ErrorAction SilentlyContinue) { throw 'the app did not close' }
    }
    Start-Sleep -Milliseconds 500
    if (Test-Path -LiteralPath $new) { Remove-Item -LiteralPath $new -Recurse -Force }
    Expand-Archive -LiteralPath $Zip -DestinationPath $new
    if (-not (Test-Path -LiteralPath (Join-Path $new 'bin\pkp2nx-gui.exe'))) {
        throw 'the download has no bin\pkp2nx-gui.exe'
    }
    # The player's portable data is never taken from a download.
    foreach ($keep in 'data', 'portable.txt') {
        $p = Join-Path $new ('bin\' + $keep)
        if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Recurse -Force }
    }
    # An update that was cut off (the PC went off) can have left the portable data in $old. It comes
    # back; when the app has made new data since, $old stays under another name.
    $oldData = Join-Path $old 'bin\data'
    if ((Test-Path -LiteralPath $oldData) -and (Test-Path -LiteralPath (Join-Path $Root 'bin\data'))) {
        $kept = $old + '-kept-' + (Get-Date -Format yyyyMMdd-HHmmss)
        Move-Item -LiteralPath $old -Destination $kept
        Say "older portable data kept in $kept"
    }
    foreach ($keep in 'data', 'portable.txt') {
        $from = Join-Path $old ('bin\' + $keep)
        $at = Join-Path $Root ('bin\' + $keep)
        if ((Test-Path -LiteralPath $from) -and -not (Test-Path -LiteralPath $at)) {
            Move-Item -LiteralPath $from -Destination $at
            Say "$keep brought back from an update that was cut off"
        }
    }
    if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force }
    New-Item -ItemType Directory -Path $old | Out-Null
    foreach ($item in Get-ChildItem -LiteralPath $new -Force) {
        $cur = Join-Path $Root $item.Name
        if (Test-Path -LiteralPath $cur) { Move-Item -LiteralPath $cur -Destination (Join-Path $old $item.Name) }
        $swapped += $item.Name
        Move-Item -LiteralPath $item.FullName -Destination $cur
    }
    # The portable data and its marker come along from the old bin.
    foreach ($keep in 'data', 'portable.txt') {
        $from = Join-Path $old ('bin\' + $keep)
        if (Test-Path -LiteralPath $from) {
            Move-Item -LiteralPath $from -Destination (Join-Path $Root ('bin\' + $keep))
            $dataMoved += $keep
        }
    }
    $ok = $true
    Remove-Item -LiteralPath $new -Recurse -Force -ErrorAction SilentlyContinue
    Say "updated $Root from $Zip"
    # The app's own copy of the download, which it put beside this script.
    if ((Split-Path -Parent $Zip) -eq $PSScriptRoot) { Remove-Item -LiteralPath $Zip -Force -ErrorAction SilentlyContinue }
} catch {
    Say ("failed: " + $_)
    # The portable data goes back to the old bin first: nothing below may remove it.
    foreach ($keep in $dataMoved) {
        $at = Join-Path $Root ('bin\' + $keep)
        if (Test-Path -LiteralPath $at) { Move-Item -LiteralPath $at -Destination (Join-Path $old ('bin\' + $keep)) }
    }
    foreach ($name in $swapped) {
        $cur = Join-Path $Root $name
        if (Test-Path -LiteralPath $cur) { Remove-Item -LiteralPath $cur -Recurse -Force }
        $back = Join-Path $old $name
        if (Test-Path -LiteralPath $back) { Move-Item -LiteralPath $back -Destination $cur }
    }
    if ($swapped.Count) { Say 'old files put back' }
    # Tests (-NoStart) have nobody to press OK: the log is enough there.
    if (-not $NoStart) { Tell ("The update did not install, and the app was left as it was (" + $_ + "). " +
          "Download the new version by hand from the release page. Details: " + $log) }
}
if (-not $NoStart) { Start-Process -FilePath (Join-Path $Root 'bin\pkp2nx-gui.exe') }
if (-not $ok) { exit 1 }
