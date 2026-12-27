param([string]$OutDir, [switch]$Test)
$ErrorActionPreference='Stop'
$fw = "$env:windir\Microsoft.NET\Framework\v4.0.30319"
$meta = "$env:windir\System32\WinMetadata"
$refs = @("System.dll","System.Core.dll","System.Drawing.dll","System.Windows.Forms.dll",
    "$fw\System.Runtime.dll","$fw\System.Runtime.InteropServices.WindowsRuntime.dll",
    "$fw\System.Runtime.WindowsRuntime.dll",
    "$meta\Windows.Foundation.winmd","$meta\Windows.Media.winmd","$meta\Windows.Graphics.winmd",
    "$meta\Windows.Globalization.winmd","$meta\Windows.Storage.winmd") | ForEach-Object { "/reference:$_" }
$src = @("$PSScriptRoot\EchoPanel.cs","$PSScriptRoot\Readout.cs")
New-Item -Path $OutDir -ItemType Directory -Force | Out-Null
if($Test) {
    & "$fw\csc.exe" /nologo /codepage:65001 /optimize+ /platform:anycpu /target:exe /main:EchoTest "/out:$OutDir\echo_test.exe" @refs @src "$PSScriptRoot\EchoTest.cs"
    if ($LASTEXITCODE) {throw 'Panel test build failed'}
    & "$OutDir\echo_test.exe"
    if ($LASTEXITCODE) {throw 'Panel test failed'}
} else {
    & "$fw\csc.exe" /nologo /codepage:65001 /optimize+ /platform:anycpu /target:winexe /main:EchoPanel "/out:$OutDir\echo_panel.exe" @refs @src
    if ($LASTEXITCODE) {throw 'Panel build failed'}
}
