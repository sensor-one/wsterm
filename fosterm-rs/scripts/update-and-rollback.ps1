<#
.SYNOPSIS
    Safe offline/intranet portable upgrade & one-click rollback utility for FOSTerm (Rust Edition).

.DESCRIPTION
    - Verifies SHA-256 checksum before extracting any update archive
    - Backs up the running directory's `fosterm.exe` to `fosterm.exe.prev`
    - Preserves user SQLite data (`%LOCALAPPDATA%\FOSTerm\fosterm.db`) untouched
    - Supports `-Rollback` to restore `fosterm.exe.prev` cleanly
#>
param(
    [string]$InstallDir = "",
    [string]$ZipPath = "",
    # Defaults to <ZipPath>.sha256. A matching checksum is required.
    [string]$ChecksumPath = "",
    [switch]$Rollback
)

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($InstallDir)) {
    $InstallDir = Split-Path -Parent $MyInvocation.MyCommand.Path
}

$InstallDir = (Resolve-Path -LiteralPath $InstallDir).ProviderPath
$CurrentExe = Join-Path $InstallDir "fosterm.exe"
$BackupExe = Join-Path $InstallDir "fosterm.exe.prev"

# Ensure no running fosterm.exe process inside InstallDir holds a file lock.
$Running = Get-Process -Name "fosterm" -ErrorAction SilentlyContinue | Where-Object {
    $_.Path -and ($_.Path -ieq $CurrentExe)
}
if ($Running) {
    throw "检测到 $CurrentExe 正在运行，请先关闭 FOSTerm 后再执行更新或回退。"
}

if ($Rollback) {
    if (-not (Test-Path $BackupExe)) {
        throw "未找到备份文件 $BackupExe，无法执行回退。"
    }
    if (Test-Path -LiteralPath $CurrentExe) {
        [System.IO.File]::Replace($BackupExe, $CurrentExe, [System.Management.Automation.Language.NullString]::Value)
    } else {
        [System.IO.File]::Move($BackupExe, $CurrentExe)
    }
    Write-Host "[OK] 已回退至上一版本 $CurrentExe（用户资料库未做任何改动）"
    exit 0
}

if ([string]::IsNullOrWhiteSpace($ZipPath) -or -not (Test-Path -LiteralPath $ZipPath -PathType Leaf)) {
    throw "请通过 -ZipPath 指定待升级的便携版 ZIP 文件。"
}

if ([string]::IsNullOrWhiteSpace($ChecksumPath)) {
    $ChecksumPath = "$ZipPath.sha256"
}
if (-not (Test-Path -LiteralPath $ChecksumPath -PathType Leaf)) {
    throw "缺少校验文件 $ChecksumPath，已中止更新。"
}
$ZipPath = (Resolve-Path -LiteralPath $ZipPath).ProviderPath
$ActualHash = (Get-FileHash -LiteralPath $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()
$ZipName = Split-Path -Leaf $ZipPath
$ExpectedHash = $null
foreach ($line in Get-Content -LiteralPath $ChecksumPath) {
    $t = $line.Trim()
    if ($t -match '^([0-9a-fA-F]{64})\s+\*?(.+)$') {
        if ($Matches[2].Trim() -ieq $ZipName) {
            $ExpectedHash = $Matches[1].ToLowerInvariant()
            break
        }
    }
}
if (-not $ExpectedHash) {
    throw "在 $ChecksumPath 中未找到 $ZipName 的 SHA-256 记录。"
}
if ($ExpectedHash -ne $ActualHash) {
    throw "SHA-256 校验失败！期望 $ExpectedHash，实际 $ActualHash。已中止更新，原程序保持不变。"
}
Write-Host "[OK] SHA-256 校验通过 ($ActualHash)"

$TempDir = Join-Path $InstallDir ("fosterm_upgrade_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $TempDir | Out-Null
try {
    Expand-Archive -LiteralPath $ZipPath -DestinationPath $TempDir -Force
    $NewExe = Join-Path $TempDir "fosterm.exe"
    if (-not (Test-Path $NewExe)) {
        throw "升级包内未找到 fosterm.exe，已中止更新。"
    }

    if (Test-Path -LiteralPath $CurrentExe) {
        [System.IO.File]::Replace($NewExe, $CurrentExe, $BackupExe)
    } else {
        [System.IO.File]::Move($NewExe, $CurrentExe)
    }
    $NewReadme = Join-Path $TempDir "README-Portable.txt"
    if (Test-Path $NewReadme) {
        Copy-Item -Force $NewReadme (Join-Path $InstallDir "README-Portable.txt")
    }
    Write-Host "[OK] 已成功更新 $CurrentExe（上一版本已备份至 $BackupExe，用户资料库保持不变）"
} finally {
    $Staging = Get-Item -LiteralPath $TempDir -ErrorAction SilentlyContinue
    if ($Staging -and $Staging.Parent.FullName -eq $InstallDir -and
        $Staging.Name -match '^fosterm_upgrade_[0-9a-f]{32}$' -and
        -not ($Staging.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $Staging.FullName -Recurse -Force -ErrorAction SilentlyContinue
    }
}
