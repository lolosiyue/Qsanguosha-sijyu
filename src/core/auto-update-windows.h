#pragma once
// Run with system Windows PowerShell outside the installation directory.
// File.Replace keeps a backup for each changed file, including the EXE.
// Preserve unrelated files such as local assets, settings and replays.
static constexpr char windowsHelper[] = R"PS(
$ErrorActionPreference = 'Stop'
$work = (Get-Location).Path
$root = $env:QSAN_TARGET
$exe = Join-Path $root 'QSanguosha.exe'
$stage = Join-Path $work 'stage'
$backup = Join-Path $work 'previous'
$archive = Join-Path $work 'payload.zip'
$changes = [Collections.Generic.Stack[object]]::new()

function Assert-PlainPath($path) {
    while ($path) {
        if ([IO.File]::Exists($path) -or [IO.Directory]::Exists($path)) {
            if ([IO.File]::GetAttributes($path) -band [IO.FileAttributes]::ReparsePoint) {
                throw 'Unsafe installation link'
            }
        }
        $path = [IO.Path]::GetDirectoryName($path)
    }
}

function Prepare-Update {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.File]::Copy($env:QSAN_PAYLOAD, $archive)
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $env:QSAN_DIGEST) {
        throw 'Digest changed'
    }
    $zip = [IO.Compression.ZipFile]::OpenRead($archive)
    try {
        if ($zip.Entries.Count -gt 200000) { throw 'Too many members' }
        [long]$total = 0
        foreach ($item in $zip.Entries) {
            $total += $item.Length
            $name = $item.FullName.Replace('/','\').TrimEnd('\')
            if ($total -gt 8GB -or !$name -or [IO.Path]::IsPathRooted($name) -or
                $name.Contains(':') -or $name -match '(^|\\)([^\\]*[. ]|CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\\|$)') {
                throw 'Unsafe ZIP entry'
            }
        }
        [IO.Compression.ZipFileExtensions]::ExtractToDirectory($zip, $stage)
    } finally { $zip.Dispose() }
    [IO.File]::Delete($archive)
    $tree = $stage
    $items = @(Get-ChildItem -LiteralPath $stage -Force)
    if ($items.Count -eq 1 -and $items[0].PSIsContainer) { $tree = $items[0].FullName }
    if (![IO.File]::Exists((Join-Path $tree 'QSanguosha.exe'))) { throw 'Missing GUI' }
    foreach ($file in Get-ChildItem -LiteralPath $tree -Recurse -File -Force) {
        $rel = $file.FullName.Substring($tree.Length + 1)
        $dest = [IO.Path]::Combine($root, $rel)
        Assert-PlainPath $dest
        [pscustomobject]@{ File=$file.FullName; Dest=$dest; Old=[IO.Path]::Combine($backup, $rel) }
    }
}

function Start-Game {
    $env:QSAN_UPDATE_RESTART = $work
    if ($env:QSAN_MUTE) {
        return Start-Process -FilePath $exe -ArgumentList '--mute' -WorkingDirectory $root -PassThru
    }
    Start-Process -FilePath $exe -WorkingDirectory $root -PassThru
}

try {
    $parent = Get-Process -Id ([int]$env:QSAN_PARENT)
    $mutex = [Threading.Mutex]::new($false, 'Local\QSanguoshaPortableUpdate')
    if (!$mutex.WaitOne(0)) { throw 'Update already running' }
    $plan = @(Prepare-Update)
    [IO.File]::WriteAllText((Join-Path $work 'ready'), '')
    for ($i=0; $i -lt 600; $i++) {
        if ([IO.File]::Exists((Join-Path $work 'go')) -and $parent.HasExited) { break }
        Start-Sleep -Milliseconds 100
    }
    if ($i -eq 600) {
        [IO.Directory]::Delete($stage, $true)
        exit
    }
} catch {
    [IO.File]::WriteAllText((Join-Path $work 'failed'), $_.Exception.Message)
    exit 1
}
try {
    foreach ($item in $plan) {
        Assert-PlainPath $item.Dest
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($item.Dest))
        if ([IO.File]::Exists($item.Dest)) {
            [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($item.Old))
            [IO.File]::Replace($item.File, $item.Dest, $item.Old)
        } else {
            [IO.File]::Move($item.File, $item.Dest)
        }
        $changes.Push($item)
    }
    $child = Start-Game
    for ($i=0; $i -lt 1200; $i++) {
        if ([IO.File]::Exists((Join-Path $work 'started'))) { break }
        if ($child.HasExited) { throw 'New game stopped during startup' }
        Start-Sleep -Milliseconds 100
    }
} catch {
    while ($changes.Count) {
        $item = $changes.Pop()
        if ([IO.File]::Exists($item.Old)) {
            [IO.File]::Replace($item.Old, $item.Dest, $item.File)
        } else {
            [IO.File]::Delete($item.Dest)
        }
    }
    Start-Game
}
)PS";
