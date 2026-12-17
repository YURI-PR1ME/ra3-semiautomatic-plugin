# Build both 1.12 profiles and refresh dist\. Do not replace DLLs while the
# game is running. Pass -GameFile for Steam 1.12 and -RetailGameFile for the
# retail 1.12 executable to run the read-only game image checks.
param([string]$CompilerDir = "", [string]$GameFile = "", [string]$RetailGameFile = "")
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
if (!(Test-Path -LiteralPath $tempBase)) { $tempBase = $env:TEMP }
$work = Join-Path $tempBase ("RA3Adjutant_" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $work | Out-Null
$old = @($env:TEMP, $env:TMP, $env:TMPDIR, $env:Path)
try {
    $env:TMP = $env:TEMP = $env:TMPDIR = $work
    $env:Path = "$CompilerDir;$env:Path"
    $flags = @("-m32", "-std=gnu++17", "-O1", "-static")
    $tests = @("corona_test", "selection_test", "handoff_test", "delegation_test", "orders_test",
               "tactics_test", "orders_win32_test", "hotkeys_win32_test", "panel_win32_test",
               "panel_routing_test")
    $profiles = @(
        @{ Name = "steam";  Define = @(); Game = $GameFile },
        @{ Name = "retail"; Define = @("-DRA3_BUILD_RETAIL=1"); Game = $RetailGameFile }
    )
    foreach ($profile in $profiles) {
        $profileOut = Join-Path $root ("build\" + $profile.Name)
        New-Item -ItemType Directory -Path $profileOut -Force | Out-Null
        foreach ($case in $tests) {
            $test = Join-Path $work ($profile.Name + "_" + $case + ".exe")
            & $gxx @flags @($profile.Define) (Join-Path $root "tests\$case.cpp") -o $test -lgdi32 -luser32
            if ($LASTEXITCODE -ne 0) { throw "$($profile.Name) $case compile failed" }
            $check = Join-Path $profileOut ($case + ".exe")
            Copy-Item -LiteralPath $test -Destination $check -Force
            if ($profile.Game -and $case -in @("delegation_test", "orders_test")) {
                & $check $profile.Game
            } else {
                & $check
            }
            if ($LASTEXITCODE -ne 0) { throw "$($profile.Name) $case failed" }
        }
    }
    $dllSteam = Join-Path $work "adjutant.dll"
    $dllRetail = Join-Path $work "adjutant_retail.dll"
    $exe = Join-Path $work "adjutant_launcher.exe"
    & $gxx @flags -shared (Join-Path $PSScriptRoot "adjutant_test.cpp") -o $dllSteam -static-libgcc -static-libstdc++ "-Wl,--subsystem,windows" -lkernel32 -luser32 -lgdi32 "-Wl,--kill-at"
    if ($LASTEXITCODE -ne 0) { throw "Steam DLL build failed" }
    & $gxx @flags -DRA3_BUILD_RETAIL=1 -shared (Join-Path $PSScriptRoot "adjutant_test.cpp") -o $dllRetail -static-libgcc -static-libstdc++ "-Wl,--subsystem,windows" -lkernel32 -luser32 -lgdi32 "-Wl,--kill-at"
    if ($LASTEXITCODE -ne 0) { throw "Retail DLL build failed" }
    & $gxx @flags -mwindows (Join-Path $PSScriptRoot "adjutant_launcher.cpp") -o $exe -static-libgcc -static-libstdc++ "-Wl,--subsystem,windows" -lkernel32 -luser32 -lgdi32 -lshell32 -ladvapi32
    if ($LASTEXITCODE -ne 0) { throw "Launcher build failed" }
    foreach ($f in @($dllSteam, $dllRetail, $exe)) {
        $bytes = [IO.File]::ReadAllBytes($f)
        $pe = [BitConverter]::ToInt32($bytes, 0x3c)
        if ([BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550 -or [BitConverter]::ToUInt16($bytes, $pe+4) -ne 0x14c) {
            throw "Expected a 32-bit PE file: $f"
        }
    }
    Copy-Item -LiteralPath $dllSteam,$dllRetail,$exe -Destination $out -Force
    $distDir = Join-Path $root "dist"
    New-Item -ItemType Directory -Path $distDir -Force | Out-Null
    Copy-Item -LiteralPath $dllSteam,$dllRetail,$exe -Destination $distDir -Force
    Write-Host "32-bit builds ready in $out and $distDir"
} finally {
    $env:TEMP, $env:TMP, $env:TMPDIR, $env:Path = $old
    $leaves = @("adjutant.dll", "adjutant_retail.dll", "adjutant_launcher.exe")
    foreach ($profile in @("steam", "retail")) {
        foreach ($case in @("corona_test", "selection_test", "handoff_test", "delegation_test", "orders_test",
                            "tactics_test", "orders_win32_test", "hotkeys_win32_test", "panel_win32_test",
                            "panel_routing_test")) {
            $leaves += "${profile}_${case}.exe"
        }
    }
    foreach ($leaf in $leaves) {
        $file = Join-Path $work $leaf
        if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file -Force }
    }
    if (!(Get-ChildItem -LiteralPath $work -Force)) { Remove-Item -LiteralPath $work }
}
