# Installs a downloaded PKP2NX Windows zip over the app's folder, after the
# app has closed (the desktop app starts this and quits). The zip was
# checked by the app first (o2n_fetch.py app-update: signed SHA256SUMS).
# What it replaces goes to <root>\.pkp2nx-previous; the portable data
# (bin\data, bin\portable.txt) stays. A failure puts the old files back.
# Then the app starts again, unless -NoStart (tests).
param([int]$AppPid = 0, [Parameter(Mandatory)][string]$Zip, [Parameter(Mandatory)][string]$Root,
      [switch]$NoStart)
$ErrorActionPreference = 'Stop'
$log = Join-Path ([IO.Path]::GetTempPath()) 'pkp2nx-update.log'
function Say($m) { Add-Content -LiteralPath $log -Value ("{0} {1}" -f (Get-Date -Format s), $m) }
$new = Join-Path $Root '.pkp2nx-update-new'
$old = Join-Path $Root '.pkp2nx-previous'
$swapped = @()
$ok = $false
try {
    if ($AppPid -gt 0) { Wait-Process -Id $AppPid -Timeout 120 -ErrorAction SilentlyContinue }
    Start-Sleep -Milliseconds 500
    if (Test-Path -LiteralPath $new) { Remove-Item -LiteralPath $new -Recurse -Force }
    Expand-Archive -LiteralPath $Zip -DestinationPath $new
    if (-not (Test-Path -LiteralPath (Join-Path $new 'bin\pkp2nx-gui.exe'))) {
        throw 'the download has no bin\pkp2nx-gui.exe'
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
        if (Test-Path -LiteralPath $from) { Move-Item -LiteralPath $from -Destination (Join-Path $Root ('bin\' + $keep)) }
    }
    Remove-Item -LiteralPath $new -Recurse -Force
    $ok = $true
    Say "updated $Root from $Zip"
} catch {
    Say ("failed: " + $_)
    foreach ($name in $swapped) {
        $cur = Join-Path $Root $name
        if (Test-Path -LiteralPath $cur) { Remove-Item -LiteralPath $cur -Recurse -Force }
        $back = Join-Path $old $name
        if (Test-Path -LiteralPath $back) { Move-Item -LiteralPath $back -Destination $cur }
    }
    if ($swapped.Count) { Say 'old files put back' }
}
if (-not $NoStart) { Start-Process -FilePath (Join-Path $Root 'bin\pkp2nx-gui.exe') }
if (-not $ok) { exit 1 }
