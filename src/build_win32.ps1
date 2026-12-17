# Rebuild into build\dist. Do not replace a DLL while the game is running.
param([string]$CompilerDir = "", [string]$GameFile = "")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$name = "i686-w64-mingw32-g++.exe"
if (!$CompilerDir) {
    $found = Get-Command $name -ErrorAction SilentlyContinue
    if ($found) { $CompilerDir = $found.DirectoryName }
    else { $CompilerDir = Join-Path (Split-Path -Parent $root) "toolchain\mingw\mingw32\bin" }
}
$gxx = (Get-Item -LiteralPath (Join-Path $CompilerDir $name)).FullName
$out = Join-Path $root "build\dist"
New-Item -ItemType Directory -Path $out -Force | Out-Null
$tempBase = Join-Path $env:LOCALAPPDATA "Temp\Low"
if (!(Test-Path -LiteralPath $tempBase)) { $tempBase=$env:TEMP }
$work = Join-Path $tempBase ("RA3Handoff_" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $work | Out-Null
$old = @($env:TEMP, $env:TMP, $env:TMPDIR, $env:Path)
try {
    $env:TMP = $env:TEMP = $env:TMPDIR = $work
    $env:Path = "$CompilerDir;$env:Path"
    $flags = @("-m32", "-std=gnu++17", "-O1", "-static")
    $tests = @("corona_test", "selection_test", "handoff_test", "delegation_test", "orders_test", "tactics_test", "orders_win32_test", "hotkeys_win32_test", "panel_win32_test", "panel_routing_test")
    foreach ($case in $tests) {
        $test = Join-Path $work "$case.exe"
        & $gxx @flags (Join-Path $root "tests\$case.cpp") -o $test -lgdi32 -luser32
        if ($LASTEXITCODE -ne 0) { throw "$case compile failed" }
        $check = Join-Path $root "build\$case.exe"
        Copy-Item -LiteralPath $test -Destination $check -Force
        if ($GameFile -and $case -in @("delegation_test","orders_test")) {
            & $check $GameFile
        } else { & $check }
        if ($LASTEXITCODE -ne 0) { throw "$case failed" }
    }
    $dll = Join-Path $work "adjutant.dll"
    $exe = Join-Path $work "adjutant_launcher.exe"
    & $gxx @flags -shared (Join-Path $PSScriptRoot "adjutant_test.cpp") -o $dll -static-libgcc -static-libstdc++ "-Wl,--subsystem,windows" -lkernel32 -luser32 -lgdi32 "-Wl,--kill-at"
    if ($LASTEXITCODE -ne 0) { throw "DLL build failed" }
    & $gxx @flags -mwindows (Join-Path $PSScriptRoot "adjutant_launcher.cpp") -o $exe -static-libgcc -static-libstdc++ "-Wl,--subsystem,windows" -lkernel32 -luser32 -lgdi32 -lshell32 -ladvapi32
    if ($LASTEXITCODE -ne 0) { throw "Launcher build failed" }
    foreach ($f in @($dll, $exe)) {
        $bytes = [IO.File]::ReadAllBytes($f)
        $pe = [BitConverter]::ToInt32($bytes, 0x3c)
        if ([BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550 -or [BitConverter]::ToUInt16($bytes, $pe+4) -ne 0x14c) {
            throw "Expected a 32-bit PE file: $f"
        }
    }
    Copy-Item -LiteralPath $dll,$exe -Destination $out -Force
    Write-Host "32-bit builds ready in $out"
} finally {
    $env:TEMP, $env:TMP, $env:TMPDIR, $env:Path = $old
    foreach ($leaf in (@('adjutant.dll','adjutant_launcher.exe') + @($tests | ForEach-Object { "$_.exe" }))) {
        $file = Join-Path $work $leaf
        if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file -Force }
    }
    if (!(Get-ChildItem -LiteralPath $work -Force)) { Remove-Item -LiteralPath $work }
}
