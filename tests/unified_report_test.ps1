$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$dir=Join-Path $root 'build/unified-report'
New-Item -ItemType Directory -Path $dir -Force | Out-Null
$log=Join-Path $dir 'mixed.log'
@(
    'RA3 Adjutant v2.7.1 (steam-2012) loaded'
    'compat: phase=match seq=1 env=stock-1.12'
    'compat: phase=match seq=1 solo-slot=8'
    'setup: sequence=1 outcome=6'
    'RA3 Online Adjutant v2.9.0-online-merge2 (steam-2012) loaded'
    'orders: source=ai msg=move ids=[1234]'
    'compat: phase=match seq=1 env=corona-3.259'
    'setup: sequence=1 outcome=2'
    'RA3 Adjutant v2.7.1 (retail-2009) loaded'
    'compat: phase=match seq=1 env=stock-1.12'
    'compat: phase=match seq=1 reason=local-ai-exists'
    'setup: sequence=1 outcome=3'
) | Set-Content -Encoding ASCII -LiteralPath $log
$rows=@(& (Join-Path $root 'Get-MatchReport.ps1') $log)
if ($rows.Count -ne 2 -or $rows[0].LocalSlot -ne 8 -or $rows[0].AiSamples -ne 0 -or
    $rows[0].Outcome -ne 'ready' -or $rows[1].Outcome -ne 'existing' -or
    $rows[1].Reason -ne 'local-ai-exists') { throw 'Mixed mode report failed' }
Write-Host 'PASS: mixed single-player and online sessions in one log'
