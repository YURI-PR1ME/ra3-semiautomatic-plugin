$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$scriptFile=Join-Path $root 'Compare-LinkProbe5.ps1'
$dir=Join-Path $root 'build\ping-tests'
New-Item -ItemType Directory -Path $dir -Force | Out-Null
$leftPath=Join-Path $dir 'left.log'
$rightPath=Join-Path $dir 'right.log'
function New-PingLog([int]$Slot,[int]$Seq) {
    "RA3 Adjutant v2.7.1-linkprobe5 (steam-2012) loaded  (build test)"
    "compat: phase=match seq=$Seq env=corona-3.259"
    "link-probe: match-begin seq=$Seq local=$Slot schema=5 frame=0 state=0 mode=0 flag=0 group=9"
    "link-probe: match seq=$Seq client=ra3bn-2.0.0.4 installed=34/34 player=0 index=$Slot"
    "link-probe: team seq=$Seq stage=dispatch frame=111 clock=1 index=2 group=1"
    "link-probe: team seq=$Seq stage=append frame=141 clock=1 index=2 group=9"
    "link-probe: ping seq=$Seq n=1 stage=dispatch frame=142 clock=1 index=2 group=9 event=ADJ_PING"
    "link-probe: ping seq=$Seq n=2 stage=dispatch frame=204 clock=1 index=3 group=9 event=ADJ_PING"
}
$a=@(New-PingLog 2 4)
$b=@(New-PingLog 3 8)
function Test-PingPair($leftLog,$rightLog,[string]$expected) {
    Set-Content -LiteralPath $leftPath -Value $leftLog -Encoding ascii
    Set-Content -LiteralPath $rightPath -Value $rightLog -Encoding ascii
    $r=& $scriptFile $leftPath $rightPath
    if ($r.Verdict -ne $expected) { throw "Expected $expected, got $($r.Verdict)" }
}
Test-PingPair $a $b 'BidirectionalAligned'
$r=& $scriptFile $leftPath
if ($r.Verdict -ne 'SingleLog' -or $r.LeftEvents.Count -ne 2 -or $r.Left -notlike '*appends=1*') {throw 'Single log'}
Test-PingPair $a $a 'SameLocalSlot'
Test-PingPair $a $b[0..6] 'CountDifference'
Test-PingPair $a[0..5] $b[0..5] 'NoEvents'
Test-PingPair $a[0..6] $b[0..6] 'OneWayOnly'
Test-PingPair $a ($b -replace 'frame=204','frame=205') 'FrameDifference'
Test-PingPair $a ($b -replace 'index=3 group=9','index=2 group=9') 'SenderOrOrderDifference'
Test-PingPair $a ($b -replace 'n=2','n=3') 'IncompleteTrace'
Test-PingPair $a ($b -replace 'event=ADJ_PING','event=ADJ_') 'IncompleteTrace'
Test-PingPair $a ($b -replace '34/34','33/34') 'PartialCoverage'
Test-PingPair $a ($b+'link-probe: coverage-lost seq=8 installed=33/34') 'PartialCoverage'
Test-PingPair $a ($b+'link-probe: ping-invalid seq=8 frame=0 index=3 local=3') 'IncompleteTrace'
Test-PingPair $a ($b -replace 'corona-3.259','stock-1.12') 'EnvironmentMismatch'
Test-PingPair $a ($b+($b[-1] -replace 'n=2','n=3')) 'Duplicate'
Test-PingPair ($a+($a[-1] -replace 'n=2','n=3' -replace 'frame=204','frame=305')) ($b+($b[-1] -replace 'n=2','n=3' -replace 'frame=204','frame=305')) 'ExtraEvents'
Test-PingPair ($a+$a[0..5]) $b 'CountDifference'
if ((& $scriptFile $leftPath $rightPath -LeftFromEnd 2).Verdict -ne 'BidirectionalAligned') {throw 'Round selection'}
Set-Content -LiteralPath $leftPath -Value ($a+($a -replace 'schema=5','schema=4')) -Encoding ascii
$rejected=$false
try { $null=& $scriptFile $leftPath $rightPath } catch { $rejected=$_.Exception.Message -like 'Expected a LinkProbe5 round*' }
if (!$rejected) {throw 'Used a stale round'}
Write-Host 'PASS: LinkProbe5 log matching, dispatch only, two directions, bad coverage, partial and stale rounds'
