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
# Windows moves nothing that a program has open, as a virus scanner has new files for some seconds.
# Not Move-Item: it takes a folder's files one by one, and one that is open leaves half of them behind.
function Put($from, $to) {
    $until = (Get-Date).AddSeconds(45)
    while ($true) {
        try {
            if (Test-Path -LiteralPath $from -PathType Container) { [IO.Directory]::Move($from, $to) }
            else { [IO.File]::Move($from, $to) }
            return
        }
        catch { if ((Get-Date) -gt $until) { throw } }
        Pause-Shown 300
    }
}
# The app has closed: a small window says what goes on.
$form = $null
$label = $null
function Show-Words($m) {
    if ($NoStart) { return }
    try {
        if (-not $script:form) {
            Add-Type -AssemblyName System.Windows.Forms, System.Drawing
            $script:form = New-Object System.Windows.Forms.Form
            $script:form.Text = 'PKP2NX'
            $script:form.ClientSize = New-Object System.Drawing.Size(400, 90)
            $script:form.FormBorderStyle = 'FixedDialog'
            $script:form.StartPosition = 'CenterScreen'
            $script:form.ControlBox = $false
            $script:label = New-Object System.Windows.Forms.Label
            $script:label.Dock = 'Fill'
            $script:label.TextAlign = 'MiddleCenter'
            $script:label.Font = New-Object System.Drawing.Font('Segoe UI', 11)
            $script:form.Controls.Add($script:label)
            $script:form.Show()
            $script:form.Activate()
        }
        $script:label.Text = $m
        [System.Windows.Forms.Application]::DoEvents()
    } catch { }
}
function Pause-Shown($ms) {
    if ($script:form) { [System.Windows.Forms.Application]::DoEvents() }
    Start-Sleep -Milliseconds $ms
}
function Close-Words { if ($script:form) { $script:form.Close(); $script:form = $null } }
try {
    if ($AppPid -gt 0) {
        # Windows still lists a program for a moment after it has ended: HasExited says so.
        $until = (Get-Date).AddSeconds(120)
        while (($app = Get-Process -Id $AppPid -ErrorAction SilentlyContinue) -and -not $app.HasExited) {
            if ((Get-Date) -gt $until) { throw 'the app did not close' }
            Start-Sleep -Milliseconds 200
        }
    }
    Start-Sleep -Milliseconds 500
    if (Test-Path -LiteralPath $new) { Remove-Item -LiteralPath $new -Recurse -Force }
    Show-Words 'Installing the update. PKP2NX opens again in a moment.'
    # Beside this thread, which keeps the window alive.
    $unpack = [PowerShell]::Create().AddScript({
        param($zip, $to)
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [IO.Compression.ZipFile]::ExtractToDirectory($zip, $to)
    }).AddArgument($Zip).AddArgument($new)
    $going = $unpack.BeginInvoke()
    while (-not $going.IsCompleted) { Pause-Shown 50 }
    [void]$unpack.EndInvoke($going)
    # Opened again in the meantime: its folder cannot be moved until it is closed.
    $until = (Get-Date).AddMinutes(5)
    while (Get-Process -Name pkp2nx-gui -ErrorAction SilentlyContinue |
           Where-Object { $_.Path -eq (Join-Path $Root 'bin\pkp2nx-gui.exe') }) {
        if ($NoStart -or (Get-Date) -gt $until) { throw 'PKP2NX was opened again before the update was done' }
        Show-Words 'Please close PKP2NX. The update then goes on.'
        Pause-Shown 300
    }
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
        Put $old $kept
        Say "older portable data kept in $kept"
    }
    foreach ($keep in 'data', 'portable.txt') {
        $from = Join-Path $old ('bin\' + $keep)
        $at = Join-Path $Root ('bin\' + $keep)
        if ((Test-Path -LiteralPath $from) -and -not (Test-Path -LiteralPath $at)) {
            Put $from $at
            Say "$keep brought back from an update that was cut off"
        }
    }
    if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force }
    New-Item -ItemType Directory -Path $old | Out-Null
    foreach ($item in Get-ChildItem -LiteralPath $new -Force) {
        $cur = Join-Path $Root $item.Name
        if (Test-Path -LiteralPath $cur) { Put $cur (Join-Path $old $item.Name) }
        $swapped += $item.Name
        Put $item.FullName $cur
    }
    # The portable data and its marker come along from the old bin.
    foreach ($keep in 'data', 'portable.txt') {
        $from = Join-Path $old ('bin\' + $keep)
        if (Test-Path -LiteralPath $from) {
            Put $from (Join-Path $Root ('bin\' + $keep))
            $dataMoved += $keep
        }
    }
    $ok = $true
    Remove-Item -LiteralPath $new -Recurse -Force -ErrorAction SilentlyContinue
    Say "updated $Root from $Zip"
    # The app's own copy of the download, which it put beside this script.
    if ((Split-Path -Parent $Zip) -eq $PSScriptRoot) { Remove-Item -LiteralPath $Zip -Force -ErrorAction SilentlyContinue }
} catch {
    Close-Words
    Say ("failed: " + $_)
    # The portable data goes back to the old bin first: nothing below may remove it.
    # One that stays open does not keep the others from going back.
    $why = $_.Exception.GetBaseException().Message
    $left = @()
    foreach ($keep in $dataMoved) {
        $at = Join-Path $Root ('bin\' + $keep)
        try { if (Test-Path -LiteralPath $at) { Put $at (Join-Path $old ('bin\' + $keep)) } }
        catch { $left += 'bin'; Say ("$keep not put back: " + $_) }
    }
    foreach ($name in $swapped) {
        if ($left -contains $name) { continue }
        $cur = Join-Path $Root $name
        $back = Join-Path $old $name
        try {
            if (Test-Path -LiteralPath $cur) { Put $cur (Join-Path $new $name) }
            if (Test-Path -LiteralPath $back) { Put $back $cur }
        } catch { $left += $name; Say ("$name not put back: " + $_) }
    }
    if ($swapped.Count -and -not $left.Count) { Say 'old files put back' }
    $state = 'the app was left as it was'
    if ($left.Count) { $state = 'some old files could not be put back: ' + ($left -join ', ') }
    # Tests (-NoStart) have nobody to press OK: the log is enough there.
    if (-not $NoStart) { Tell ("The update did not install, and " + $state + " (" + $why + "). " +
          "Download the new version by hand from the release page. Details: " + $log) }
}
Close-Words
if (-not $NoStart) { Start-Process -FilePath (Join-Path $Root 'bin\pkp2nx-gui.exe') }
if (-not $ok) { exit 1 }
