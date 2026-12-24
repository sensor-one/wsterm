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
$thirdBinDirs = @(Get-Item (Join-Path $RepoRoot "third\*\winx\bin") -ErrorAction SilentlyContinue |
    Where-Object { $_.PSIsContainer } |
    Select-Object -ExpandProperty FullName)
$env:PATH = ((@($binDir, (Join-Path $QtDir 'bin')) + $thirdBinDirs + @($env:PATH)) -join ";")
$env:QT_QPA_PLATFORM_PLUGIN_PATH = Join-Path $QtDir "plugins\platforms"

$tests = @("test_libvterm", "test_mouse", "test_reflow", "test_sftp_upload", "test_crt_buttonbar", "test_ssh_path", "test_audit_fixes", "test_output_highlighter", "test_windterm_import", "test_session_security", "test_update_policy")

# The pane test exercises the application itself. Reuse the VS Release build
# and its link settings, replacing the GUI entry point with the test main.
$project = Join-Path $RepoRoot "build\woterm\woterm.vcxproj"
$appObjects = Join-Path $RepoRoot "build\woterm\woterm.dir\Release"
if ((Test-Path $project) -and (Test-Path "$appObjects\main.obj")) {
    $tests += "test_pane_lifecycle"
}

foreach ($t in $tests) {
    Write-Host "=== Compiling & Running $t ==="
    $src = Join-Path $PSScriptRoot "$t.cpp"
    $exe = Join-Path $outDir "$t.exe"
    $obj = Join-Path $outDir "$t.obj"
    $extraSources = @()
    $extraLibs = @()
    if ($t -eq "test_pane_lifecycle") {
        $vc = [xml](Get-Content -LiteralPath $project -Raw)
        $link = ($vc.Project.ItemDefinitionGroup | Where-Object { $_.Condition -like '*Release|*' }).Link
        $rsp = Join-Path $outDir "$t.rsp"
        $items = @($link.AdditionalLibraryDirectories.Split(';') |
            Where-Object { $_ -and $_ -notmatch '\$|%' } | ForEach-Object { '/LIBPATH:"' + $_ + '"' })
        $items += @($link.AdditionalDependencies.Split(';') |
            Where-Object { $_ -like '*.lib' -and $_ -notlike '*qtmain.lib' } | ForEach-Object { '"' + $_ + '"' })
        $items += @(Get-ChildItem $appObjects -Filter '*.obj' |
            Where-Object { $_.Name -ne 'main.obj' } | ForEach-Object { '"' + $_.FullName + '"' })
        Set-Content -LiteralPath $rsp -Value $items -Encoding Unicode
        & cl.exe /nologo /c /EHsc /MD /utf-8 /std:c++17 /DNDEBUG /DQT_NO_DEBUG `
            /I"$QtDir\include" /I"$QtDir\include\QtCore" /I"$QtDir\include\QtGui" /I"$QtDir\include\QtWidgets" `
            /I"$kxtermDir" /I"$wotermDir" /I"$RepoRoot\kxutil" /Fo:"$obj" "$src"
        if ($LASTEXITCODE -ne 0) { throw "Failed to compile $t (exit $LASTEXITCODE)" }
        & link.exe /nologo /SUBSYSTEM:CONSOLE /OUT:"$exe" "$obj" "@$rsp"
        if ($LASTEXITCODE -ne 0) { throw "Failed to link $t (exit $LASTEXITCODE)" }
        & "$exe"
        if ($LASTEXITCODE -ne 0) { throw "Test $t failed (exit $LASTEXITCODE)" }
        continue
    }
    if ($t -eq "test_session_security") {
        $extraSources = @(Join-Path $wotermDir "qwocredentialstore.cpp")
        $extraLibs = @("kxutil.lib", "crypt32.lib")
        $obj = "$outDir/"
    }

    & cl.exe /nologo /EHsc /MD /utf-8 `
        /I"$QtDir\include" `
        /I"$QtDir\include\QtCore" `
        /I"$QtDir\include\QtGui" `
        /I"$QtDir\include\QtWidgets" `
        /I"$QtDir\include\QtXml" `
        /I"$kxtermDir" `
        /I"$wotermDir" `
        /I"$RepoRoot\kxutil" `
        "$src" @extraSources `
        /Fe:"$exe" `
        /Fo:"$obj" `
        /link `
        /LIBPATH:"$QtDir\lib" `
        /LIBPATH:"$binDir" `
        Qt5Core.lib Qt5Gui.lib Qt5Widgets.lib Qt5Xml.lib kxterm.lib @extraLibs

    if ($LASTEXITCODE -ne 0) {
        throw "Failed to compile $t (exit $LASTEXITCODE)"
    }

    & "$exe"
    if ($LASTEXITCODE -ne 0) {
        throw "Test $t failed (exit $LASTEXITCODE)"
    }
}

Write-Host "=== ALL TEST SUITES PASSED ==="
