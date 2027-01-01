<#
.SYNOPSIS
    Build and package a standalone, zero-DLL Windows x64 portable archive of FOSTerm (Rust Edition).

.DESCRIPTION
    - Compiles `fosterm-app` in Release mode (`--offline` supported)
    - Stages a clean portable bundle separate from any coexisting legacy C++ installation
    - Generates a ZIP archive and matching `.sha256` checksum manifest for intranet distribution
#>
param(
    [string]$Version = "0.2.0",
    [string]$OutputDir = "",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = Resolve-Path (Join-Path $ScriptDir "..")
if ([string]::IsNullOrWhiteSpace($OutputDir)) {
    $OutputDir = Join-Path $RepoRoot "dist"
}

$env:PATH = "$env:USERPROFILE\.cargo\bin;$env:PATH"

if (-not $SkipBuild) {
    Write-Host "[1/4] Building FOSTerm Rust Release binary..."
    Push-Location $RepoRoot
    try {
        cargo build --release --offline -p fosterm-app
        if ($LASTEXITCODE -ne 0) {
            throw "cargo build failed with exit code $LASTEXITCODE"
        }
    } finally {
        Pop-Location
    }
}

$ExePath = Join-Path $RepoRoot "target\release\fosterm.exe"
if (-not (Test-Path $ExePath)) {
    throw "Release binary not found: $ExePath"
}

Write-Host "[2/4] Staging portable package..."
$PkgName = "FOSTerm-rust-v$Version-windows-x64-portable"
$StageDir = Join-Path $OutputDir $PkgName
if (Test-Path $StageDir) {
    Remove-Item -Recurse -Force $StageDir
}
New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

Copy-Item $ExePath (Join-Path $StageDir "fosterm.exe")
Copy-Item (Join-Path $ScriptDir "update-and-rollback.ps1") (Join-Path $StageDir "update-and-rollback.ps1")

$ReadmeText = @"
FOSTerm (Pure Rust + Win32 Native + GDI ClearType) v$Version
=============================================================

1. 零依赖绿色运行
   - 单一可执行文件 fosterm.exe（无 Qt DLL、无 OpenGL/Direct3D 依赖），适合无显卡 Windows 虚拟机与日常运维。
   - 双击 fosterm.exe 即可运行；默认资料库位于 %LOCALAPPDATA%\FOSTerm\fosterm.db。

2. 与旧版并存与数据隔离
   - 本便携版目录与旧版完全独立；数据文件为 fosterm.db，绝不修改旧版 server.db。
   - 首次使用时可通过「文件 -> 从旧版 FOSTerm (server.db) 迁移导入...」以只读副本方式安全迁移会话。
   - 如需完全便携隔离数据目录，可在启动前设置环境变量：FOSTERM_DATA_DIR=<自定义目录>。

3. 内网覆盖更新与一键回退
   - 升级：powershell -ExecutionPolicy Bypass -File .\update-and-rollback.ps1 -ZipPath <新版本.zip> -ChecksumPath <新版本.zip.sha256>
   - 回退：powershell -ExecutionPolicy Bypass -File .\update-and-rollback.ps1 -Rollback
"@
Set-Content -Path (Join-Path $StageDir "README-Portable.txt") -Value $ReadmeText -Encoding UTF8

Write-Host "[3/4] Creating ZIP archive..."
$ZipPath = Join-Path $OutputDir "$PkgName.zip"
if (Test-Path $ZipPath) {
    Remove-Item -Force $ZipPath
}
Compress-Archive -Path (Join-Path $StageDir "*") -DestinationPath $ZipPath -CompressionLevel Optimal

Write-Host "[4/4] Generating SHA-256 manifest..."
$ZipHash = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()
$ExeHash = (Get-FileHash -Path (Join-Path $StageDir "fosterm.exe") -Algorithm SHA256).Hash.ToLowerInvariant()
$ChecksumPath = "$ZipPath.sha256"
Set-Content -Path $ChecksumPath -Value "$ZipHash  $PkgName.zip" -Encoding Ascii

$ZipSizeMb = [math]::Round((Get-Item $ZipPath).Length / 1MB, 2)
$ExeSizeMb = [math]::Round((Get-Item $ExePath).Length / 1MB, 2)

Write-Host ""
Write-Host "Portable build complete:"
Write-Host "  EXE:      $ExePath ($ExeSizeMb MB, SHA256=$ExeHash)"
Write-Host "  ZIP:      $ZipPath ($ZipSizeMb MB)"
Write-Host "  SHA256:   $ChecksumPath ($ZipHash)"
