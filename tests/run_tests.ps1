param(
    [Parameter(Mandatory = $true)]
    [string]$QtDir,

    [string]$RepoRoot = ""
)

$ErrorActionPreference = 'Stop'

if ([string]::IsNullOrWhiteSpace($RepoRoot)) {
    $RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
}

$binDir = Join-Path $RepoRoot "bin"
$kxtermDir = Join-Path $RepoRoot "kxterm"
$wotermDir = Join-Path $RepoRoot "woterm"
$outDir = Join-Path $RepoRoot "build\tests"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$env:FOSTERM_REPO_ROOT = $RepoRoot
$env:PATH = "$binDir;$(Join-Path $QtDir 'bin');$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = Join-Path $QtDir "plugins\platforms"

$tests = @("test_libvterm", "test_mouse", "test_reflow", "test_sftp_upload", "test_crt_buttonbar", "test_ssh_path", "test_audit_fixes", "test_output_highlighter", "test_windterm_import")

foreach ($t in $tests) {
    Write-Host "=== Compiling & Running $t ==="
    $src = Join-Path $PSScriptRoot "$t.cpp"
    $exe = Join-Path $outDir "$t.exe"
    $obj = Join-Path $outDir "$t.obj"

    & cl.exe /nologo /EHsc /MD /utf-8 `
        /I"$QtDir\include" `
        /I"$QtDir\include\QtCore" `
        /I"$QtDir\include\QtGui" `
        /I"$QtDir\include\QtWidgets" `
        /I"$QtDir\include\QtXml" `
        /I"$kxtermDir" `
        /I"$wotermDir" `
        "$src" `
        /Fe:"$exe" `
        /Fo:"$obj" `
        /link `
        /LIBPATH:"$QtDir\lib" `
        /LIBPATH:"$binDir" `
        Qt5Core.lib Qt5Gui.lib Qt5Widgets.lib Qt5Xml.lib kxterm.lib

    if ($LASTEXITCODE -ne 0) {
        throw "Failed to compile $t (exit $LASTEXITCODE)"
    }

    & "$exe"
    if ($LASTEXITCODE -ne 0) {
        throw "Test $t failed (exit $LASTEXITCODE)"
    }
}

Write-Host "=== ALL TEST SUITES PASSED ==="
