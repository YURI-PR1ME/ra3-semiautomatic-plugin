param(
    [string]$CompilerDir = '',
    [string]$OutDir = '',
    [switch]$Legacy06
)

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $here
if ([string]::IsNullOrWhiteSpace($CompilerDir)) {
    $found = Get-Command 'i686-w64-mingw32-g++.exe' -ErrorAction SilentlyContinue
    if ($found) {
        $CompilerDir = $found.DirectoryName
    } else {
        $CompilerDir = Join-Path (Split-Path -Parent $root) 'toolchain\mingw\mingw32\bin'
    }
}
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $root 'build'
}
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null

$gxx = Join-Path $CompilerDir 'i686-w64-mingw32-g++.exe'
if (-not (Test-Path -LiteralPath $gxx)) {
    throw "找不到 32 位 MinGW 编译器：$gxx"
}

$common = @(
    '-std=c++17', '-O2', '-Wall', '-Wextra',
    '-finput-charset=UTF-8', '-fexec-charset=UTF-8',
    '-static', '-static-libgcc', '-static-libstdc++'
)

if (!$Legacy06) {
    $common += '-DCHATPROBE_ECHO'
    & (Join-Path $root 'panel\build.ps1') -OutDir $OutDir
    if ($LASTEXITCODE) {throw "Panel build failed"}
}
$dll = Join-Path $OutDir 'chat_probe.dll'
& $gxx @common -shared -o $dll (Join-Path $here 'chat_probe.cpp') `
    -lkernel32 -luser32
if ($LASTEXITCODE -ne 0) { throw "chat_probe.dll 构建失败" }

$exe = Join-Path $OutDir 'chat_probe_injector.exe'
& $gxx @common -mwindows -o $exe (Join-Path $here 'chat_probe_injector.cpp') `
    -lkernel32 -luser32 -ladvapi32 -lgdi32
if ($LASTEXITCODE -ne 0) { throw "chat_probe_injector.exe 构建失败" }

Get-Item -LiteralPath $dll, $exe | Select-Object Name, Length, LastWriteTime | Format-Table -AutoSize
