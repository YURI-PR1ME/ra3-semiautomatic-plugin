$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$tool=Join-Path $root 'Compare-OnlineBeta.ps1'
$dir=Join-Path $root 'build\beta-report'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$left=Join-Path $dir 'a.log'
$right=Join-Path $dir 'b.log'
function New-BetaSample([int]$local,[int]$seq) {
    "RA3 Online Adjutant v2.8.0-online-beta1 (steam-2012) loaded"
    "online: match-begin seq=$seq env=corona-3.259 enabled=1 mode=selected difficulty=2 code=112"
    "online: targets seq=$seq local=$local slots=[2,3] count=2"
    foreach ($slot in 2,3) { "online: create seq=$seq slot=$slot player=000$local ai=AAA mgr=BBB difficulty=2" }
    "online: setup seq=$seq outcome=6 thread=1"
    "online: ready seq=$seq local=$local slots=[2,3] count=2"
    foreach ($slot in 2,3) {
        $f=10*$slot
        if ($slot -eq $local) { "online: inject seq=$seq frame=$($f-2) slot=$slot index=$slot group=81 count=1 ids=[777]" }
        "online: dispatch seq=$seq frame=$f slot=$slot group=81 count=1 ids=[777]"
        "online: payload seq=$seq frame=$f slot=$slot group=81 count=1 trace=00000309"
        "online: event seq=$seq frame=$f slot=$slot group=81 action=delegate idCount=1"
        "online: apply seq=$seq slot=$slot action=delegate changed=1 skipped=0 failed=0 expired=0"
    }
    "online: audit seq=$seq frame=300 slot=2 messages=4 groups=2 trace=F0000001"
}
function Test-BetaReport($a,$b,$expected) {
    Set-Content -Encoding ascii -LiteralPath $left -Value $a
    Set-Content -Encoding ascii -LiteralPath $right -Value $b
    try { $result=(& $tool $left $right).Verdict }
    catch { $result=$_.Exception.Message }
    if ($result -notlike $expected) { throw "Expected $expected, got $result" }
}
$a=@(New-BetaSample 2 1)
$b=@(New-BetaSample 3 4)
Test-BetaReport $a $b 'BothDirectionsMatched'
Test-BetaReport $a ($b -replace 'code=112','code=102' -replace 'mode=selected','mode=full') 'SettingsMismatch*'
Test-BetaReport $a ($b -replace 'frame=30 ','frame=31 ') 'First difference*'
Test-BetaReport $a ($b -replace 'trace=F0000001','trace=E0000001') 'First difference*'
Test-BetaReport $a $a 'Both logs*'
Test-BetaReport $a ($b -notmatch 'online: inject') 'Unmatched sends*'
Test-BetaReport $a ($b -notmatch 'online: apply') 'Incomplete apply*'
Test-BetaReport $a ($b -replace 'failed=0','failed=1') 'Round*failed=1*'
Test-BetaReport $a ($b -replace 'v2.8.0-online-beta1','v2.8.0-online-alpha1b') 'Expected an online beta round*'
Test-BetaReport $a[0..6] $b[0..6] 'NoEvents'
$disabled=@($a[0],($a[1] -replace 'enabled=1','enabled=0' -replace '112','012'),'online: setup seq=1 outcome=2 thread=1')
Test-BetaReport ($a+$disabled) ($b+$disabled) 'DisabledBoth'
if ((& $tool $left $right -LeftFromEnd 2 -RightFromEnd 2).Verdict -ne 'BothDirectionsMatched') { throw 'Round isolation failed' }
Write-Host 'PASS: Beta1 paired logs, settings, missing records, timing, audits, disabled and repeated rounds'

function New-ExchangeSample([int]$local,[int]$seq,[bool]$aOn=$true,[bool]$bOn=$true) {
    $m=if ($local -eq 2) {'full'} else {'selected'}
    $d=if ($local -eq 2) {2} else {3}
    $cfg=@{2="$([int]$aOn)02";3="$([int]$bOn)13"}
    $active=@(2,3 | Where-Object {$cfg[$_] -like '1??'})
    $e=[int]($local -in $active)
    "RA3 Online Adjutant v2.8.0-online-beta2 (steam-2012) loaded"
    "online: match-begin seq=$seq env=corona-3.259 enabled=$e mode=$m difficulty=$d code=$($cfg[$local])"
    "online: targets seq=$seq local=$local slots=[2,3] count=2"
    "online: setup seq=$seq outcome=8 thread=1"
    foreach ($slot in 2,3) { "online: config-slot seq=$seq frame=30 slot=$slot code=$($cfg[$slot])" }
    "online: config-commit seq=$seq frame=30 targets=0000C offers=0000C confirmations=0000C"
    foreach ($slot in $active) {
        "online: create-start seq=$seq frame=30 slot=$slot code=$($cfg[$slot])"
        "online: create seq=$seq slot=$slot player=000$local ai=AAA mgr=BBB difficulty=$slot"
    }
    "online: setup seq=$seq outcome=$(2+4*$e) thread=1"
    "online: ready seq=$seq local=$local slots=[$($active -join ',')] count=$($active.Count)"
}
$x=@(New-ExchangeSample 2 5)
$y=@(New-ExchangeSample 3 7)
Test-BetaReport $x $y 'NoEvents'
if ((& $tool $left $right).SlotCodes -ne '2=102,3=113') {throw 'Wrong committed profile'}
Test-BetaReport $x ($y -replace 'slot=2 code=102','slot=2 code=112') 'First difference*'
Test-BetaReport $x ($y -replace 'create-start seq=7 frame=30','create-start seq=7 frame=31') 'Round*creation frame*'
Test-BetaReport $x ($y -replace 'difficulty=3$','difficulty=2') 'Round*committed table*'
Test-BetaReport $x ($y -replace 'confirmations=0000C','confirmations=00008') 'Round*incomplete configuration commit*'
Test-BetaReport $x ($y -replace 'frame=30 slot=3','frame=29 slot=3') 'Round*'
Test-BetaReport $x ($y -notmatch 'config-commit') 'Round*'
Test-BetaReport $x ($y+'online: control seq=7 frame=1620 slot=2 why=prune') 'Unequal log tails*'
Test-BetaReport $x ($y+'online: config-abort seq=7 frame=30 reason=missing-offer') 'Round*config-abort*'
Test-BetaReport $x $b 'SettingsMismatch*'
Test-BetaReport ($a+$x) ($b+$y) 'NoEvents'
Test-BetaReport ($x+@($a -match 'online: (inject|dispatch|payload|event|apply)' -replace 'seq=1 ','seq=5 ')) ($y+@($b -match 'online: (inject|dispatch|payload|event|apply)' -replace 'seq=4 ','seq=7 ')) 'BothDirectionsMatched'
Test-BetaReport @(New-ExchangeSample 2 1 $false $true) @(New-ExchangeSample 3 3 $false $true) 'NoEvents'
Test-BetaReport @(New-ExchangeSample 2 2 $false $false) @(New-ExchangeSample 3 1 $false $false) 'DisabledBoth'
Write-Host 'PASS: Beta2 mixed settings and actions, wrong table, commit, order, unequal tails, per-slot disable and repeated matches'

function New-PresetSample([int]$view,[int]$serial) {
    $round=New-ExchangeSample $view $serial
    foreach ($row in $round) {
        if ($row -match 'outcome=8 ') {continue}
        if ($row -match 'online: config-commit') {
            "online: preset-commit seq=$serial stage=pre-team slots=[2,3]"
        } else {
            $row -replace 'online-beta2','online-beta3-preset' -replace 'frame=30 ','stage=pre-team '
        }
    }
    foreach ($slot in 2,3) { "online: team-check seq=$serial frame=1 slot=$slot status=ok" }
}
$p=@(New-PresetSample 2 1)
$q=@(New-PresetSample 3 6)
Test-BetaReport $p $q 'NoEvents'
Test-BetaReport $q $p 'NoEvents'
if ((& $tool $left $right).SlotCodes -ne '2=102,3=113') {throw 'Preset order changed with local slot'}
Test-BetaReport $p ($q -replace 'slot=2 code=102','slot=2 code=112') 'Round*wrong preset table*'
Test-BetaReport $p ($q -replace 'stage=pre-team','frame=30') 'Round*'
Test-BetaReport $p ($q -notmatch 'team-check') 'Missing valid team checks'
Test-BetaReport $p ($q+'online: team-check seq=6 frame=30 slot=2 status=same-team') 'Round*same-team*'
Test-BetaReport $p ($q+'online: config-send seq=6 frame=1 slot=3') 'Round*unexpected preset*'
Test-BetaReport $p $y 'SettingsMismatch*'
Test-BetaReport ($p+@($a -match 'online: (inject|dispatch|payload|event|apply)')) ($q+@($b -match 'online: (inject|dispatch|payload|event|apply)' -replace 'seq=4 ','seq=6 ')) 'BothDirectionsMatched'
Write-Host 'PASS: Beta3 fixed table, both views, pre-team timing, missing or invalid teams, mixed versions and two-way actions'
