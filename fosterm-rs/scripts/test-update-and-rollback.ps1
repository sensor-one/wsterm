# Isolated smoke test for Windows PowerShell 5.1 and PowerShell 7.
$ErrorActionPreference = "Stop"
$Updater = Join-Path $PSScriptRoot "update-and-rollback.ps1"
$Parent = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\')
$Root = Join-Path $Parent ("fosterm_test_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $Root | Out-Null
try {
    $Install = (New-Item -ItemType Directory -Path (Join-Path $Root "install")).FullName
    $Exe = Join-Path $Install "fosterm.exe"
    $Db = Join-Path $Install "fosterm.db"
    $Zip = Join-Path $Root "package.zip"
    $Source = Join-Path $Root "fosterm.exe"
    [IO.File]::WriteAllText($Exe, "old")
    [IO.File]::WriteAllText($Db, "untouched")
    [IO.File]::WriteAllText($Source, "new")
    Compress-Archive -LiteralPath $Source -DestinationPath $Zip
    foreach ($Case in @("missing", "wrong", "valid", "rollback")) {
        if ($Case -eq "wrong") {
            Set-Content -LiteralPath "$Zip.sha256" -Value (("0" * 64) + "  package.zip") -Encoding Ascii
        }
        if ($Case -eq "valid") {
            Set-Content -LiteralPath "$Zip.sha256" -Value ((Get-FileHash -LiteralPath $Zip).Hash + "  package.zip") -Encoding Ascii
        }
        $Expected = if ($Case -eq "valid") { "new" } else { "old" }
        $Failed = $false
        try {
            if ($Case -eq "rollback") {
                & $Updater -InstallDir $Install -Rollback
            } else {
                & $Updater -InstallDir $Install -ZipPath $Zip
            }
        } catch {
            if ($Case -notin @("missing", "wrong")) { throw }
            $Failed = $true
        }
        if ($Failed -ne ($Case -in @("missing", "wrong")) -or
            [IO.File]::ReadAllText($Exe) -ne $Expected -or
            [IO.File]::ReadAllText($Db) -ne "untouched") {
            throw "Failed $Case"
        }
        Write-Host "PASS $Case"
    }
} finally {
    $Created = Get-Item -LiteralPath $Root
    if ($Created.Parent.FullName -eq $Parent -and $Created.Name -match '^fosterm_test_[0-9a-f]{32}$' -and
        -not ($Created.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $Created.FullName -Recurse -Force
    }
}
