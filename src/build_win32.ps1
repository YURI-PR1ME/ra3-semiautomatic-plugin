# Build both 1.12 DLL profiles, embed them into the launcher, and refresh
# dist\. The distributed result is a single EXE. Do not replace it while the
# game is running. Pass -GameFile for Steam 1.12 and -RetailGameFile for the
# retail 1.12 executable to run the read-only game image checks. Pass
# -OnlineAlpha for the multi-slot online alpha source and build\online-alpha1b
# output; this leaves dist\ untouched. -OnlineBeta builds the online beta2
# launcher into build\online-beta2 with independent settings and reports.
# -OnlinePreset builds the early two-slot experiment into build\online-beta3-preset.
# -OnlineTiming uses the preset pair and selects a creation phase for each game.
# -OnlineMerge exchanges profiles in the room and binds them before TeamSetup.
# -Unified adds the single-player pair and an explicit pre-load selector.
param([string]$CompilerDir = "", [string]$GameFile = "", [string]$RetailGameFile = "",
      [switch]$OnlineAlpha, [switch]$OnlineBeta, [switch]$OnlinePreset,
      [switch]$OnlineReceiver, [switch]$OnlineTiming, [switch]$OnlineMerge, [switch]$Unified)
$onlineModes = @($OnlineAlpha, $OnlineBeta, $OnlinePreset, $OnlineReceiver, $OnlineTiming, $OnlineMerge, $Unified) |
    Where-Object { $_ }
if ($onlineModes.Count -gt 1) { throw "Select one build mode" }
if ($Unified) { $OnlineMerge=$true }
if ($OnlineTiming) { $OnlinePreset=$true }
if ($OnlineMerge) { $OnlineBeta=$true }
if ($OnlinePreset) { $OnlineBeta=$true }
$isOnline = $OnlineAlpha -or $OnlineBeta -or $OnlineReceiver
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$name = "i686-w64-mingw32-g++.exe"
if (!$CompilerDir) {
    $found = Get-Command $name -ErrorAction SilentlyContinue
    if ($found) { $CompilerDir = $found.DirectoryName }
    else { $CompilerDir = Join-Path (Split-Path -Parent $root) "toolchain\mingw\mingw32\bin" }
}
$gxx = (Get-Item -LiteralPath (Join-Path $CompilerDir $name)).FullName
$windres = @(
    (Join-Path $CompilerDir "i686-w64-mingw32-windres.exe"),
    (Join-Path $CompilerDir "windres.exe")
) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
$dllSource = if ($isOnline) { "online_adjutant.cpp" } else { "adjutant_test.cpp" }
$out = Join-Path $root $(if ($OnlineReceiver) { "build\online-receiver" } elseif ($OnlinePreset) { "build\online-beta3-preset" } elseif ($OnlineBeta) { "build\online-beta2" } elseif ($OnlineAlpha) { "build\online-alpha1b" } else { "build\dist" })
$buildDefine = @()
if ($OnlineMerge) {
    $out = Join-Path $root "build\online-merge2"
    $buildDefine += "-DRA3_ONLINE_MERGE"
}
$launcherDefine = @()
if ($Unified) {
    $out = Join-Path $root "build\unified"
    $launcherDefine += "-DRA3_UNIFIED_LAUNCHER"
}
if ($OnlineTiming) {
    $out = Join-Path $root "build\ai-timing"
    $buildDefine += "-DRA3_ONLINE_TIMING"
}
if ($OnlineReceiver) { $buildDefine += @("-DRA3_ONLINE_BETA", "-DRA3_ONLINE_RECEIVER") }
if ($OnlineBeta) { $buildDefine += "-DRA3_ONLINE_BETA" }
if ($OnlinePreset) { $buildDefine += "-DRA3_ONLINE_PRESET" }
if ($OnlineAlpha) { $buildDefine += "-DRA3_ONLINE_ALPHA" }
New-Item -ItemType Directory -Path $out -Force | Out-Null
$tempBase = Join-Path $env:LOCALAPPDATA "Temp\Low"
if (!(Test-Path -LiteralPath $tempBase)) { $tempBase = $env:TEMP }
$work = Join-Path $tempBase ("RA3Adjutant_" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $work | Out-Null
$old = @($env:TEMP, $env:TMP, $env:TMPDIR, $env:Path)
try {
    if (!$windres) { throw "windres.exe not found in $CompilerDir" }
    $env:TMP = $env:TEMP = $env:TMPDIR = $work
    $env:Path = "$CompilerDir;$env:Path"
    $flags = @("-m32", "-std=gnu++17", "-O1", "-static")
    $tests = @("corona_test", "selection_test", "handoff_test", "delegation_test", "orders_test",
               "tactics_test", "orders_win32_test", "hotkeys_win32_test", "panel_win32_test",
               "panel_routing_test", "online_policy_test", "entry_hook_test")
    if ($OnlineBeta) { $tests += "online_beta_test" }
    if ($OnlinePreset) { $tests += "online_preset_test" }
    if ($OnlineTiming) { $tests += "online_timing_test" }
    if ($OnlineMerge) { $tests += @("online_room_protocol_test","online_preset_test","online_merge_test","online_tactics_test","online_tactics_panel_test") }
    if ($OnlineReceiver) { $tests += "online_room_protocol_test" }
    if ($Unified) { $tests += "unified_launcher_test" }
    $profiles = @(
        @{ Name = "steam";  Define = @(); Game = $GameFile },
        @{ Name = "retail"; Define = @("-DRA3_BUILD_RETAIL=1"); Game = $RetailGameFile }
    )
    # Existing build\steam and build\retail contain tracked historical tests.
    $testRoot = Join-Path $root $(if ($Unified) { "build\unified-tests" } else { "build" })
    foreach ($profile in $profiles) {
        $profileOut = Join-Path $testRoot $profile.Name
        New-Item -ItemType Directory -Path $profileOut -Force | Out-Null
        foreach ($case in $tests) {
            $test = Join-Path $work ($profile.Name + "_" + $case + ".exe")
            $testLibs = @("-lgdi32", "-luser32")
            if ($case -eq "unified_launcher_test") { $testLibs += @("-lshell32", "-ladvapi32") }
            & $gxx @flags @($profile.Define) (Join-Path $root "tests\$case.cpp") -o $test @testLibs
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
    if ($OnlineBeta) { & (Join-Path $root "tests\online_beta_report_test.ps1") }
    if ($OnlineMerge) { & (Join-Path $root "tests\online_merge_report_test.ps1") }
    if ($Unified) { & (Join-Path $root "tests\unified_report_test.ps1") }
    $dllSteam = Join-Path $work "adjutant.dll"
    $dllRetail = Join-Path $work "adjutant_retail.dll"
    $exe = Join-Path $work "adjutant_launcher.exe"
    $sources = @(Join-Path $PSScriptRoot $dllSource)
    if ($OnlineReceiver -or $OnlineMerge) { $sources += (Join-Path $PSScriptRoot "online_room_sync.cpp") }
    $payloads = @($dllSteam,$dllRetail)
    $dllFlags = @("-static-libgcc", "-static-libstdc++", "-Wl,--subsystem,windows",
                  "-lkernel32", "-luser32", "-lgdi32", "-Wl,--kill-at")
    if ($Unified) {
        $soloSteam = Join-Path $work "adjutant_solo.dll"
        $soloRetail = Join-Path $work "adjutant_solo_retail.dll"
        $payloads += @($soloSteam,$soloRetail)
    }
    foreach ($profile in $profiles) {
        $retail = $profile.Name -eq "retail"
        $dll = if ($retail) { $dllRetail } else { $dllSteam }
        & $gxx @flags @buildDefine @($profile.Define) -shared @sources -o $dll @dllFlags
        if ($LASTEXITCODE -ne 0) { throw "$($profile.Name) DLL build failed" }
        if ($Unified) {
            # The solo module has no online defines or room worker.
            $solo = if ($retail) { $soloRetail } else { $soloSteam }
            & $gxx @flags @($profile.Define) -shared (Join-Path $PSScriptRoot "adjutant_test.cpp") -o $solo @dllFlags
            if ($LASTEXITCODE -ne 0) { throw "$($profile.Name) solo DLL build failed" }
        }
    }
    $resource = Join-Path $work "embedded_payloads.rc"
    $resourceObject = Join-Path $work "embedded_payloads.o"
    $rcText = @"
#include <windows.h>
#include "embedded_dlls.h"
IDR_ADJUTANT_STEAM RCDATA "$($dllSteam.Replace('\', '/'))"
IDR_ADJUTANT_RETAIL RCDATA "$($dllRetail.Replace('\', '/'))"
"@
    if ($Unified) {
        $rcText += @"

IDR_ADJUTANT_SOLO_STEAM RCDATA "$($soloSteam.Replace('\', '/'))"
IDR_ADJUTANT_SOLO_RETAIL RCDATA "$($soloRetail.Replace('\', '/'))"
"@
    }
    [IO.File]::WriteAllText($resource, $rcText, [Text.Encoding]::ASCII)
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot "embedded_dlls.h") -Destination (Join-Path $work "embedded_dlls.h") -Force
    & $windres --include-dir $work --input $resource --output $resourceObject --target pe-i386
    if ($LASTEXITCODE -ne 0) { throw "Embedded resource compile failed" }
    & $gxx @flags @buildDefine @launcherDefine -mwindows (Join-Path $PSScriptRoot "adjutant_launcher.cpp") $resourceObject -o $exe -static-libgcc -static-libstdc++ "-Wl,--subsystem,windows" -lkernel32 -luser32 -lgdi32 -lshell32 -ladvapi32
    if ($LASTEXITCODE -ne 0) { throw "Launcher build failed" }
    foreach ($f in ($payloads + @($exe))) {
        $bytes = [IO.File]::ReadAllBytes($f)
        $pe = [BitConverter]::ToInt32($bytes, 0x3c)
        if ([BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550 -or [BitConverter]::ToUInt16($bytes, $pe+4) -ne 0x14c) {
            throw "Expected a 32-bit PE file: $f"
        }
    }
    if ($Unified) {
        & (Join-Path $testRoot "steam\unified_launcher_test.exe") $exe @payloads
        if ($LASTEXITCODE -ne 0) { throw "Unified resource verification failed" }
    }
    Copy-Item -LiteralPath $exe -Destination $out -Force
    if ($isOnline) {
        $extras = if ($OnlineReceiver) { @("online-receiver.md") } elseif ($OnlinePreset) { @("online-beta3-preset.md","Compare-OnlineBeta.ps1") } elseif ($OnlineBeta) { @("online-beta2.md","Compare-OnlineBeta.ps1") } else { @("online-alpha1.md", "Compare-OnlineAlpha.ps1") }
        if ($OnlineTiming) { $extras = @("ai-timing.md","Compare-OnlineBeta.ps1","Compare-Timing.ps1") }
        if ($OnlineMerge) { $extras = @("online-merge2.md","online-merge1-retail.md","Compare-Merge.ps1") }
        if ($Unified) { $extras = @("unified.md","Compare-Merge.ps1","Get-MatchReport.ps1","CREDITS.md") }
        foreach ($extra in $extras) {
            $extraPath = Join-Path $root $extra
            if ($OnlineBeta -and !(Test-Path -LiteralPath $extraPath)) { throw "Missing $extra" }
            if (Test-Path -LiteralPath $extraPath) {
                Copy-Item -LiteralPath $extraPath -Destination $out -Force
            }
        }
        $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $out "adjutant_launcher.exe")).Hash
        Set-Content -LiteralPath (Join-Path $out "SHA256SUMS.txt") -Encoding ASCII `
            -Value ($hash + " *adjutant_launcher.exe")
    }
    if (!$isOnline) {
        $distDir = Join-Path $root "dist"
        New-Item -ItemType Directory -Path $distDir -Force | Out-Null
        Copy-Item -LiteralPath $exe -Destination $distDir -Force
    }
    $outputDirs = if ($isOnline) { @($out) } else { @($out, (Join-Path $root "dist")) }
    foreach ($dir in $outputDirs) {
        foreach ($stale in @("adjutant.dll", "adjutant_retail.dll")) {
            $stalePath = Join-Path $dir $stale
            if (Test-Path -LiteralPath $stalePath) { Remove-Item -LiteralPath $stalePath -Force }
        }
    }
    if ($Unified) {
        Write-Host "Unified single-file launcher ready in $out"
    } elseif ($OnlineMerge) {
        Write-Host "Online merge 2 single-file launcher ready in $out"
    } elseif ($OnlineReceiver) {
        Write-Host "Online receiver test single-file 32-bit launcher ready in $out"
    } elseif ($OnlineTiming) {
        Write-Host "AI timing test launcher ready in $out"
    } elseif ($OnlinePreset) {
        Write-Host "Online beta3 preset single-file 32-bit launcher ready in $out"
    } elseif ($OnlineBeta) {
        Write-Host "Online beta2 single-file 32-bit launcher ready in $out"
    } elseif ($OnlineAlpha) {
        Write-Host "Online alpha-1b single-file 32-bit launcher ready in $out"
    } else {
        Write-Host "Single-file 32-bit launcher ready in $out and $distDir"
    }
} finally {
    $env:TEMP, $env:TMP, $env:TMPDIR, $env:Path = $old
    $leaves = @("adjutant_solo.dll", "adjutant_solo_retail.dll", "adjutant.dll", "adjutant_retail.dll", "adjutant_launcher.exe",
                "embedded_payloads.rc", "embedded_payloads.o", "embedded_dlls.h")
    foreach ($profile in @("steam", "retail")) {
        foreach ($case in @("corona_test", "selection_test", "handoff_test", "delegation_test", "orders_test",
                            "tactics_test", "orders_win32_test", "hotkeys_win32_test", "panel_win32_test",
                            "panel_routing_test", "online_policy_test", "entry_hook_test", "online_beta_test", "online_preset_test",
                            "online_room_protocol_test", "online_timing_test", "online_merge_test", "online_tactics_test", "online_tactics_panel_test", "unified_launcher_test")) {
            $leaves += "${profile}_${case}.exe"
        }
    }
    foreach ($leaf in $leaves) {
        $file = Join-Path $work $leaf
        if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file -Force }
    }
    if (!(Get-ChildItem -LiteralPath $work -Force)) { Remove-Item -LiteralPath $work }
}
