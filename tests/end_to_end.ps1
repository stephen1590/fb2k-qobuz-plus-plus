<#
.SYNOPSIS
Syncs real Qobuz hearts in a throwaway foobar2000 and checks that foobar2000's own library lists every saved track.

.DESCRIPTION
Reads the hearts of the account the token belongs to and changes nothing on it. Everything is written to a temporary
folder, which is deleted afterwards. Needs PowerShell 7.4, sqlite3 and an installed 64-bit foobar2000. On Linux
foobar2000 runs through Wine.
#>
param(
    [Parameter(Mandatory)][string]$Dll,
    [Parameter(Mandatory)][string]$TokenFile,
    [string]$Foobar = ($IsWindows ? "$env:ProgramFiles/foobar2000" : '/usr/share/foobar2000'),
    [switch]$Keep
)
$ErrorActionPreference = 'Stop'
$null = Get-Command ($IsWindows ? 'sqlite3' : @('sqlite3', 'wine', 'wineserver'))
if ($IsWindows -and (Get-Process foobar2000 -ErrorAction Ignore)) { throw 'Close foobar2000 first, so that the test cannot reach it.' }

$work = [IO.Path]::GetFullPath((Join-Path ([IO.Path]::GetTempPath()) "qobuz-e2e-$PID"))
$null = New-Item -ItemType Directory $work

if (-not $IsWindows) {
    # Its own Wine setup, so that yours stays out of it.
    $wine = @{ Environment = @{ WINEPREFIX = "$work/wine"; WINEDEBUG = '-all'; WINEDLLOVERRIDES = 'winemenubuilder.exe,mscoree,mshtml=d' } }
}

function ConvertTo-WindowsPath([string]$Path) { ($IsWindows ? $Path : "Z:$Path").Replace('/', '\') }

function Start-Foobar([string]$App, [string]$Argument) {
    # Start-Process refuses an empty argument, hence the space.
    if ($IsWindows) { Start-Process "$App/foobar2000.exe" "$Argument " -WorkingDirectory $App -WindowStyle Minimized }
    else { Start-Process wine "`"$App/foobar2000.exe`" $Argument" -WorkingDirectory $App @wine }
}

function Stop-Leftovers {
    if ($IsWindows) { Get-Process foobar2000 -ErrorAction Ignore | Where-Object Path -like "$work*" | Stop-Process -Force -PassThru | Wait-Process -Timeout 10 }
    else { Start-Process wineserver '-k' -Wait @wine }
}

function Stop-Foobar([string[]]$Apps) {
    foreach ($app in $Apps) { Start-Foobar $app '/exit' }
    Start-Sleep 6
    Stop-Leftovers
    foreach ($app in $Apps) { Remove-Item "$app/profile/running" -ErrorAction Ignore }
}

# foobar2000's list of watched folders: a count, then for each a length, the path and four zero bytes.
# A portable foobar2000 stores a path on its own drive relative to its program folder, and ignores a full one.
function Set-WatchedFolder([string]$App, [string]$Folder) {
    $relative = [IO.Path]::GetRelativePath($App, $Folder).Replace('/', '\')
    $path = [Text.Encoding]::UTF8.GetBytes("file-relative://$relative\")
    $bytes = [BitConverter]::GetBytes([uint32]1) + [BitConverter]::GetBytes([uint32]$path.Length) + $path + [byte[]]::new(4)
    $null = New-Item -ItemType Directory -Force "$App/profile/library-v2.0"
    [IO.File]::WriteAllBytes("$App/profile/library-v2.0/folders", $bytes)
    # The file types to leave out, one: *.CUE. Without this file foobar2000 does not start its library.
    $bytes = [BitConverter]::GetBytes([uint32]1) + [byte][char]'*' + [BitConverter]::GetBytes([uint32]5) + [Text.Encoding]::ASCII.GetBytes('*.CUE')
    [IO.File]::WriteAllBytes("$App/profile/library-v2.0/filters", $bytes)
}

function Get-SavedCount([string]$Music) { @(Get-ChildItem $Music -Recurse -File -Filter *.qobuz -ErrorAction Ignore).Count }

function Get-ListedCount([string]$App) {
    $count = 0
    foreach ($db in Get-ChildItem "$App/profile/library-v2.0" -Recurse -Filter content.sqlite) {
        $count += [int](sqlite3 -readonly $db.FullName "select count(*) from media where name like '%.qobuz'")
    }
    $count
}

function Wait-Sync([string[]]$Folders) {
    $last = ''
    foreach ($attempt in 1..20) {
        Start-Sleep 2
        $counts = @($Folders | ForEach-Object { Get-SavedCount $_ })
        if ($counts -notcontains 0 -and "$counts" -eq $last) { return }
        $last = "$counts"
    }
}

# foobar2000 looks for a missing watched folder again about every 10 seconds, so new files can take a while to show.
function Wait-Listed([hashtable[]]$Scenarios) {
    foreach ($attempt in 1..20) {
        Start-Sleep 2
        $waiting = $Scenarios | Where-Object { $_.Listed -and (Get-ListedCount $_.App) -lt (Get-SavedCount $_.Music) }
        if (-not $waiting) { break }
    }
    Start-Sleep 3
}

try {
    # Windows that are not drawn, so that the test needs no display.
    if (-not $IsWindows) { Start-Process wine 'reg add HKCU\Software\Wine\Drivers /v Graphics /d null /f' -Wait @wine }
    $base = "$work/base"
    Copy-Item $Foobar $base -Recurse
    # A portable foobar2000 keeps its settings and account in here.
    Remove-Item "$base/profile" -Recurse -Force -ErrorAction Ignore
    $null = New-Item "$base/portable_mode_enabled", "$base/profile/user-components-x64/foo_qobuz/foo_qobuz.dll" -Force
    Copy-Item $Dll "$base/profile/user-components-x64/foo_qobuz/foo_qobuz.dll" -Force
    # The first start of a new copy can fail with or without this plugin. The second writes the settings database.
    foreach ($start in 1..2) {
        Start-Foobar $base
        Start-Sleep 7
        Stop-Foobar $base
    }

    $scenarios = @(
        @{ Name = 'library folder watched, then synced';        Watch = '';             When = 'before'; Listed = $true }
        @{ Name = 'Qobuz folder watched before it exists';      Watch = 'Qobuz';        When = 'before'; Listed = $true }
        @{ Name = 'synced, then Qobuz folder watched';          Watch = 'Qobuz';        When = 'after';  Listed = $true }
        @{ Name = 'synced, then only another folder watched';  Watch = 'Other';        When = 'after';  Listed = $false }
    )
    $token = (Get-Content $TokenFile -Raw) -replace '[\s"'']'
    $index = 0
    foreach ($scenario in $scenarios) {
        $index++
        $scenario.App = "$work/app$index"
        $scenario.Music = "$work/music$index"
        $scenario.Folder = if ($scenario.Watch) { "$($scenario.Music)/$($scenario.Watch)" } else { $scenario.Music }
        $null = New-Item -ItemType Directory $scenario.Music
        Copy-Item $base $scenario.App -Recurse
        # Through standard input, so the token never shows up in the process list.
        @"
insert or replace into configStrings(name, value) values('foo_qobuz.auth_token', '$token');
insert or replace into configStrings(name, value) values('cfg_var.15B7F2C6-E04D-4A91-BB73-920F6EC85A1D', '$((ConvertTo-WindowsPath $scenario.Music).Replace("'", "''"))');
insert or replace into configInts(name, value) values('cfg_var.59E8A713-C06B-4FD2-8C3E-7195BA204DE8', 1);
"@ | sqlite3 "$($scenario.App)/profile/config.sqlite"
        if ($scenario.When -eq 'before') { Set-WatchedFolder $scenario.App $scenario.Folder }
        Start-Foobar $scenario.App
    }
    Start-Sleep 7
    foreach ($scenario in $scenarios) { Start-Foobar $scenario.App '"/command:Sync hearts to library"' }
    Wait-Sync $scenarios.Music
    Wait-Listed @($scenarios | Where-Object When -eq 'before')
    Stop-Foobar $scenarios.App

    $later = @($scenarios | Where-Object When -eq 'after')
    foreach ($scenario in $later) {
        Set-WatchedFolder $scenario.App $scenario.Folder
        Start-Foobar $scenario.App
    }
    Start-Sleep 5
    Wait-Listed $later
    Stop-Foobar $later.App

    $failures = 0
    foreach ($scenario in $scenarios) {
        $saved = Get-SavedCount $scenario.Music
        $listed = Get-ListedCount $scenario.App
        $expected = if ($scenario.Listed) { $saved } else { 0 }
        $passed = $saved -gt 0 -and $listed -eq $expected
        if (-not $passed) { $failures++ }
        '{0}  {1}: {2} saved, {3} listed by foobar2000, {4} expected' -f ($passed ? 'PASS' : 'FAIL'), $scenario.Name, $saved, $listed, $expected
    }
    exit $failures
} finally {
    Stop-Leftovers
    if ($Keep) { "Kept $work" }
    elseif ($IsWindows) { Remove-Item $work -Recurse -Force }
    else { & rm -rf $work }  # Wine links to the whole disk in there, and rm never follows links
}
