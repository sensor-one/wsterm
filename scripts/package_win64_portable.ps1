param(
    [Parameter(Mandatory = $true)]
    [string]$QtDir,

    [string]$Version = "dev",

    [string]$RepoRoot = "",

    [string]$OutputDir = "",

    [switch]$SmokeTest
)

$ErrorActionPreference = 'Stop'

if ([string]::IsNullOrWhiteSpace($RepoRoot)) {
    $RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
}

if ([string]::IsNullOrWhiteSpace($OutputDir)) {
    $OutputDir = Join-Path $RepoRoot "release"
}

$binDir = Join-Path $RepoRoot "bin"
$privateDir = Join-Path $RepoRoot "private"
$stageDir = Join-Path $OutputDir "fosterm-win64-portable"
$stageBin = Join-Path $stageDir "bin"
$stagePrivate = Join-Path $stageDir "private"

if (Test-Path $stageDir) {
    Remove-Item -Recurse -Force $stageDir
}
New-Item -ItemType Directory -Force -Path $stageBin | Out-Null

# 1. Compile translations (.qm)
$lrelease = Join-Path $QtDir "bin\lrelease.exe"
if (Test-Path $lrelease) {
    foreach ($langCode in @("zh", "en")) {
        $tsFile = Join-Path $privateDir "languages\woterm_$langCode.ts"
        $qmFile = Join-Path $privateDir "languages\woterm_$langCode.qm"
        if (Test-Path $tsFile) {
            & $lrelease $tsFile -qm $qmFile
            if ($LASTEXITCODE -ne 0) { throw "lrelease failed for $tsFile with exit code $LASTEXITCODE" }
        }
    }
}

# 2. Copy FOSTerm executable and kx* libraries
foreach ($f in @("fosterm.exe", "kxterm.dll", "kxftp.dll", "kxutil.dll", "kxvnc.dll")) {
    $src = Join-Path $binDir $f
    if (-not (Test-Path $src)) {
        throw "Missing built binary: $src"
    }
    Copy-Item -Force $src $stageBin
}

# 3. Copy all prebuilt third-party runtime DLLs/EXEs from third/*/winx/bin
Get-ChildItem (Join-Path $RepoRoot "third\*\winx\bin") -ErrorAction SilentlyContinue | ForEach-Object {
    Get-ChildItem $_.FullName -File | Where-Object { $_.Extension -in @(".dll", ".exe") } | ForEach-Object {
        Copy-Item -Force $_.FullName $stageBin
    }
}

# 4. Deploy Qt5 runtime DLLs and plugins via windeployqt
$windeployqt = Join-Path $QtDir "bin\windeployqt.exe"
if (-not (Test-Path $windeployqt)) {
    throw "windeployqt.exe not found at $windeployqt"
}
$qmlDir = Join-Path $RepoRoot "woterm\qml"
$deployArgs = @("--release", "--no-compiler-runtime", "--no-system-d3d-compiler")
if (Test-Path $qmlDir) {
    $deployArgs += @("--qmldir", $qmlDir)
}
$deployArgs += (Join-Path $stageBin "fosterm.exe")
& $windeployqt @deployArgs
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed with exit code $LASTEXITCODE" }

# Also ensure D3Dcompiler_47.dll & opengl32sw.dll are bundled if present in Qt bin (fallback software GL)
foreach ($extraQt in @("D3Dcompiler_47.dll", "opengl32sw.dll", "libEGL.dll", "libGLESv2.dll", "Qt5RemoteObjects.dll")) {
    $qSrc = Join-Path $QtDir ("bin\" + $extraQt)
    $qDst = Join-Path $stageBin $extraQt
    if ((Test-Path $qSrc) -and -not (Test-Path $qDst)) {
        Copy-Item -Force $qSrc $stageBin
    }
}

# 5. Bundle VC++ 2022 x64 CRT runtime DLLs for zero-install portability
$crtDlls = @("vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll", "concrt140.dll")
$crtDirs = @()
if ($env:VCToolsRedistDir) {
    $crtDirs += Get-ChildItem (Join-Path $env:VCToolsRedistDir "x64") -Directory -Filter "Microsoft.VC*.CRT" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName
}
$crtDirs += "C:\Windows\System32"
foreach ($dll in $crtDlls) {
    if (-not (Test-Path (Join-Path $stageBin $dll))) {
        foreach ($d in $crtDirs) {
            $cand = Join-Path $d $dll
            if (Test-Path $cand) {
                Copy-Item -Force $cand $stageBin
                break
            }
        }
    }
}

# 6. Copy private runtime assets (themes, keytabs, skins, compiled .qm — skip raw .ts)
Copy-Item -Recurse -Force $privateDir $stagePrivate
Get-ChildItem (Join-Path $stagePrivate "languages") -Filter "*.ts" -ErrorAction SilentlyContinue | Remove-Item -Force

# 7. Copy root docs & launcher
foreach ($doc in @("LICENSE.txt", "NOTICE")) {
    $docSrc = Join-Path $RepoRoot $doc
    if (Test-Path $docSrc) {
        Copy-Item -Force $docSrc $stageDir
    }
}

$vbsContent = @'
Set fso = CreateObject("Scripting.FileSystemObject")
Set sh = CreateObject("WScript.Shell")
dir = fso.GetParentFolderName(WScript.ScriptFullName)
sh.CurrentDirectory = dir & "\bin"
sh.Run """" & dir & "\bin\fosterm.exe""", 1, False
'@
Set-Content -Path (Join-Path $stageDir "Start-FOSTerm.vbs") -Value $vbsContent -Encoding ASCII

$readmeContent = @"
FOSTerm $Version (Windows x64 Portable)
============================================================
Open-Source Multi-Protocol Terminal & Remote Workspace
License : Apache License, Version 2.0 (see LICENSE.txt)
Origin  : Independent open-source project originally derived from WoTerm (see NOTICE)

Quick Start:
  - Double-click Start-FOSTerm.vbs (or run bin\fosterm.exe directly).
  - Keep "bin" and "private" as sibling folders.
  - All Qt 5 and VC++ 2022 x64 runtime DLLs are bundled; no installer required.

Upgrade & User Data:
  - Close any running FOSTerm window and extract the new archive over your existing folder.
  - Saved sessions, encrypted credentials, and settings are stored per-user at:
    %LOCALAPPDATA%\FOSTerm\
    so overwriting the portable folder preserves all user data.
  - Upgrading from FOSTerm v0.1.8 or earlier? FOSTerm automatically copies your
    existing data from %LOCALAPPDATA%\aoyiduo\woterm\fosterm\ on first launch
    without modifying the legacy folder.
"@
Set-Content -Path (Join-Path $stageDir "README.txt") -Value $readmeContent -Encoding UTF8

# 8. Optional isolated-PATH launch smoke test
if ($SmokeTest) {
    Write-Host "=== Running isolated-PATH smoke test ==="
    if (-not ("Win32ErrorMode" -as [type])) {
        Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class Win32ErrorMode {
    [DllImport("kernel32.dll")]
    public static extern uint SetErrorMode(uint uMode);
}
"@
    }
    $oldPath = $env:PATH
    $env:PATH = "C:\Windows\System32;C:\Windows"
    # Suppress OS missing-DLL modal dialog so child fails fast with 0xC0000135 instead of hanging
    $prevErrMode = [Win32ErrorMode]::SetErrorMode(0x0001 -bor 0x0002)
    try {
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = (Join-Path $stageBin "fosterm.exe")
        $psi.WorkingDirectory = $stageBin
        $psi.UseShellExecute = $false
        $p = [System.Diagnostics.Process]::Start($psi)

        $hwnd = [IntPtr]::Zero
        for ($i = 0; $i -lt 40; $i++) {
            Start-Sleep -Milliseconds 200
            $p.Refresh()
            if ($p.HasExited) { break }
            if ($p.MainWindowHandle -ne [IntPtr]::Zero) {
                $hwnd = $p.MainWindowHandle
                break
            }
        }
        $p.Refresh()
        $alive = -not $p.HasExited
        $exitHex = if (-not $alive) { "0x{0:X8}" -f $p.ExitCode } else { "N/A" }
        $title = if ($alive) { $p.MainWindowTitle } else { "" }
        $resp = if ($alive) { $p.Responding } else { $false }
        Write-Host "SmokeTest: Alive=$alive ExitCode=$exitHex HWND=$hwnd Title=[$title] Responding=$resp"
        if ($alive) {
            $null = $p.CloseMainWindow()
            Start-Sleep -Milliseconds 800
            if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
        }
        if (-not $alive -or -not $resp -or $hwnd -eq [IntPtr]::Zero) {
            throw "Portable smoke test failed (Alive=$alive ExitCode=$exitHex HWND=$hwnd Responding=$resp)"
        }
    } finally {
        [void][Win32ErrorMode]::SetErrorMode($prevErrMode)
        $env:PATH = $oldPath
    }
}

# 9. Build final portable ZIP + SHA256SUMS.txt
$zipName = "FOSTerm-$Version-win64-portable.zip"
$zipPath = Join-Path $OutputDir $zipName
$shaPath = Join-Path $OutputDir "SHA256SUMS.txt"

if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
Compress-Archive -Path (Join-Path $stageDir "*") -DestinationPath $zipPath -CompressionLevel Optimal
$zipInfo = Get-Item $zipPath
$hash = (Get-FileHash -Algorithm SHA256 $zipPath).Hash
Set-Content -Path $shaPath -Value "$hash  $zipName" -Encoding ASCII

# 10. Generate intranet update manifest (latest.json) with changelog + history
$manifestVersion = $Version.TrimStart('v', 'V')
$parsedManifestVer = $null
[void][System.Version]::TryParse($manifestVersion, [ref]$parsedManifestVer)
$todayDate = Get-Date -Format "yyyy-MM-dd"
$currentReleaseDate = $todayDate
$currentChangelog = @("FOSTerm $Version")
$historyList = @()

$releasesFile = Join-Path $RepoRoot "scripts\releases.json"
if (Test-Path $releasesFile) {
    $relData = Get-Content -LiteralPath $releasesFile -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($relData -and $relData.releases) {
        foreach ($entry in $relData.releases) {
            $ev = ([string]$entry.version).TrimStart('v', 'V')
            if ([string]::IsNullOrWhiteSpace($ev)) { continue }
            $parsedEntryVer = $null
            if ($parsedManifestVer -and [System.Version]::TryParse($ev, [ref]$parsedEntryVer)) {
                if ($parsedEntryVer -gt $parsedManifestVer) { continue }
            }
            $edate = if ($entry.release_date) { [string]$entry.release_date } else { $todayDate }
            $enotes = @()
            if ($entry.changelog) {
                foreach ($line in $entry.changelog) {
                    $s = [string]$line
                    if (-not [string]::IsNullOrWhiteSpace($s)) { $enotes += $s }
                }
            }
            if ($ev -eq $manifestVersion) {
                $currentReleaseDate = $edate
                if ($enotes.Count -gt 0) { $currentChangelog = $enotes }
            }
            $entryPkgUrl = if ($ev -eq $manifestVersion) { $zipName } else { "FOSTerm-v$ev-win64-portable.zip" }
            $historyList += [ordered]@{
                version      = $ev
                release_date = $edate
                package_url  = $entryPkgUrl
                changelog    = $enotes
            }
        }
    }
}

$manifestObj = [ordered]@{
    version      = $manifestVersion
    release_date = $currentReleaseDate
    package_url  = $zipName
    sha256       = $hash.ToLowerInvariant()
    size         = $zipInfo.Length
    changelog    = $currentChangelog
    history      = $historyList
}
$manifestPath = Join-Path $OutputDir "latest.json"
$manifestJson = $manifestObj | ConvertTo-Json -Depth 6
[System.IO.File]::WriteAllText($manifestPath, $manifestJson + "`n", (New-Object System.Text.UTF8Encoding($false)))

Write-Host ("Packaged: {0} ({1:N2} MB)" -f $zipPath, ($zipInfo.Length / 1MB))
Write-Host ("SHA-256 : {0}" -f $hash)
Write-Host ("Manifest: {0}" -f $manifestPath)
