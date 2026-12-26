$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$report=Join-Path $root 'Compare-LinkProbe.ps1'
$dir=Join-Path $root 'build\probe-report-tests'
New-Item -ItemType Directory -Path $dir -Force | Out-Null
$a=Join-Path $dir 'A.log'
$b=Join-Path $dir 'B.log'
function New-ProbeFixture([int]$Local,[int]$Seq) {
    "RA3 Adjutant v2.7.1-linkprobe2 (steam-2012) loaded  (build test)"
    "compat: phase=match seq=$Seq env=corona-3.259"
    "link-probe: match-begin seq=$Seq local=$Local schema=2 frame=0 state=1 mode=2 flag=0"
    "link-probe: match seq=$Seq client=ra3bn-2.0.0.4 installed=34/34 player=0 index=$Local"
    $n=0
    for ($i=1;$i -le 6;$i++) {
        $slot=if ($i -le 3) {2} else {3}
        $key='{0:X16}' -f $i
        $frame=100*$i
        if ($slot -eq $Local) {
            $n++
            "link-probe: move seq=$Seq stage=collect n=$n frame=$($frame-3) clock=1 index=$slot kind=214 key=$key ch1=3 send=1 recv=0"
        }
        foreach ($stage in @('append','route','dispatch')) {
            "link-probe: move seq=$Seq stage=$stage n=$i frame=$frame clock=1 index=$slot kind=214 key=$key ch1=10 send=4 recv=5"
        }
    }
    'link-probe: summary scheduler=1200 chdispatch=1010 channel-call=20 channel1=20 send-call=7 permsg=8 altsend=0 gamespy=7'
    'link-probe: summary cbsetup=0 callback=0 packet=8 packet-call=5 batch=0 batch-call=0 enqueue=12 otherch=0 inbound=6'
}
function Assert-ProbeReport([string[]]$Data,[string]$Expected) {
    Set-Content -LiteralPath $b -Value $Data -Encoding ascii
    $result=& $report $a $b
    if ($result.Status -ne $Expected) {throw "Expected $Expected, got $($result.Status)"}
    if ($Expected -eq 'DispatchSamplesAligned' -and
        ($result.Dispatch.Pairs -ne 6 -or $result.WindowsWithTrafficAndPeerQueue -ne 6 -or $result.Left.Channel1 -ne 20 -or $result.Right.Enqueue -ne 12)) {
        throw 'incorrect match or summary parsing'
    }
}
$first=@(New-ProbeFixture 2 4)
$second=@(New-ProbeFixture 3 9)
Set-Content -LiteralPath $a -Value $first -Encoding ascii
Assert-ProbeReport $second 'DispatchSamplesAligned'
Assert-ProbeReport $first 'SameLocalSlot'
Assert-ProbeReport ($second + 'link-probe: coverage-lost seq=9 installed=32/34 first=test') 'PartialCoverage'
Assert-ProbeReport ($second -replace 'local=3','local=-1') 'UnknownPlayer'
Assert-ProbeReport ($second -replace '34/34','33/34') 'PartialCoverage'
Assert-ProbeReport ($second -replace 'frame=200 ','frame=201 ') 'DispatchDiffers'
Assert-ProbeReport ($second -replace 'frame=400 clock=1','frame=400 clock=0') 'IncompletePairs'
Assert-ProbeReport ($second -replace 'key=0000000000000002','key=0000000000000001') 'IncompletePairs'
Assert-ProbeReport ($second -notmatch 'stage=dispatch ') 'RouteOnly'
Assert-ProbeReport ($second -notmatch 'stage=dispatch |stage=route ') 'NoDispatchPairs'
Assert-ProbeReport ($second + 'link-probe: truncated seq=9 stage=dispatch') 'IncompleteTrace'
Assert-ProbeReport ($second -replace 'stage=dispatch n=6','stage=dispatch n=8') 'IncompleteTrace'
Assert-ProbeReport ($second -replace 'env=corona-3.259','env=stock-1.12') 'CheckVersions'
Assert-ProbeReport ($second + $first) 'SameLocalSlot'
$previous=& $report $a $b -RightFromEnd 2
if ($previous.Status -ne 'DispatchSamplesAligned' -or $previous.Right.Seq -ne 9) {throw 'history'}
$single=& $report $a
if ($single.AtDispatch -ne 6 -or $single.AtCollector -ne 3) {throw 'single match'}
Set-Content -LiteralPath $b -Value $second -Encoding ascii
$noCollect=$second -notmatch 'stage=collect'
Set-Content -LiteralPath $b -Value $noCollect -Encoding ascii
$incomplete=& $report $a $b
if ($incomplete.WindowsWithTrafficAndPeerQueue -ne 3 -or
    $incomplete.Channel1Windows.Count -ne 6 -or
    $null -ne $incomplete.Channel1Windows[-1].Channel1Delta) {throw 'invented window'}
Set-Content -LiteralPath $b -Value $second -Encoding ascii
Write-Host 'PASS: two perspectives, route vs dispatch, incomplete/duplicate samples, history and coverage'
