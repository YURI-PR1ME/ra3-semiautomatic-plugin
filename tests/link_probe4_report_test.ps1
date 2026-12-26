$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$scriptFile=Join-Path $root 'Compare-LinkProbe4.ps1'
$dir=Join-Path $root 'build\classic-tests'
New-Item -ItemType Directory -Path $dir -Force | Out-Null
$leftPath=Join-Path $dir 'left.log'
$rightPath=Join-Path $dir 'right.log'
function New-TimingLog([int]$Slot,[int]$Seq,[long]$BaseMs) {
    "RA3 Adjutant v2.7.1-linkprobe4 (steam-2012) loaded  (build test)"
    "compat: phase=match seq=$Seq env=corona-3.259"
    "link-probe: match-begin seq=$Seq local=$Slot schema=4 frame=0 state=0 mode=0 flag=0 button=left"
    "link-probe: match seq=$Seq client=ra3bn-2.0.0.4 installed=34/34 player=0 index=$Slot"
    $j=0
    for ($i=1;$i -le 10;$i++) {
        $index=if ($i -le 5) {2} else {3}
        $ms=$BaseMs+2000*$i
        $frame=$i*30
        $key='{0:X16}' -f $i
        if ($index -eq $Slot) {
            $j++
            "link-probe: tap seq=$Seq n=$j prior=$($frame-4) down=$($frame-3) up=$($frame-2) priorMs=$($ms-210) downMs=$($ms-200) upMs=$($ms-145) gapMs=15"
            "link-probe: choice seq=$Seq n=$j button=left selection=stable"
            "link-probe: move seq=$Seq stage=chain n=$j frame=$($frame-2) clock=1 index=$index kind=214 key=$key ch1=6 send=3 recv=0 ms=$($ms-140)"
        }
        foreach ($stage in 'append','collect','route','dispatch') {
            $f=if ($stage -eq 'append') {$frame} else {$frame+1}
            $t=if ($stage -eq 'append') {$ms} else {$ms+66}
            "link-probe: move seq=$Seq stage=$stage n=$i frame=$f clock=1 index=$index kind=214 key=$key ch1=6 send=3 recv=0 ms=$t"
        }
    }
}
$left=@(New-TimingLog 2 4 0)
$right=@(New-TimingLog 3 9 75000)
Set-Content -LiteralPath $leftPath -Value $left -Encoding ascii
function Assert-Timing([string[]]$Other,[string]$Status) {
    Set-Content -LiteralPath $rightPath -Value $Other -Encoding ascii
    $r=& $scriptFile $leftPath $rightPath
    if ($r.Status -ne $Status) {throw "Expected $Status, got $($r.Status)"}
    if ($Status -eq 'TimingSamplesReady') {
        if ($r.Pairs -ne 10 -or $r.LeftCandidates -ne 5 -or $r.RightCandidates -ne 5) {throw 'counts'}
        foreach ($row in $r.Rows) {
            if ($row.UpToAppendMs -ne 145 -or $row.UpToAppendFrames -ne 2 -or $row.MinFrames -ne 3 -or $row.MaxFrames -ne 4 -or $row.MinMs -ne 200 -or
                $row.MaxMs -ne 210 -or $row.ChainToAppend -ne 2 -or $row.QueueFrames -ne 1) {
                throw "timing bounds: $row"
            }
        }
    }
}
Assert-Timing $right 'TimingSamplesReady'
Assert-Timing $left 'SameLocalSlot'
Assert-Timing ($right -replace 'local=3','local=-1') 'UnknownPlayer'
Assert-Timing ($right -replace '34/34','32/34') 'PartialCoverage'
Assert-Timing ($right + 'link-probe: coverage-lost seq=9 installed=33/34 first=test') 'PartialCoverage'
Assert-Timing ($right -replace 'dispatch n=2 frame=61','dispatch n=2 frame=62') 'StageDifference'
Assert-Timing ($right -replace 'stage=append n=2 frame=60','stage=append n=2 frame=59') 'StageDifference'
Assert-Timing ($right -replace 'collect n=2 frame=61 clock=1','collect n=2 frame=61 clock=0') 'PartialPairs'
Assert-Timing ($right -replace '0000000000000001','0000000000000002') 'PartialPairs'
Assert-Timing ($right -replace 'kind=214','kind=215') 'NoComparableMoves'
Assert-Timing ($right -notmatch '(tap|choice) seq=') 'NeedIsolatedMoves'
Assert-Timing ($right + 'link-probe: truncated seq=9 stage=tap') 'IncompleteTrace'
Assert-Timing ($right -replace 'tap seq=9 n=3','tap seq=9 n=7') 'IncompleteTrace'
Assert-Timing ($right -replace 'gapMs=15','gapMs=150') 'IncompleteTrace'
Assert-Timing ($right + 'link-probe: tap seq=9 n=6 prior=299 down=299 up=300 priorMs=94900 downMs=94910 upMs=94930 gapMs=10' + 'link-probe: choice seq=9 n=6 button=left selection=stable') 'NeedIsolatedMoves'
if ((& $scriptFile $rightPath).Local.Ambiguous -ne 1) {throw 'two clicks for one target'}
Assert-Timing ($right -replace 'frame=300 clock=1','frame=272 clock=1' -replace 'ms=95000','ms=93050') 'StageDifference'
if ((& $scriptFile $rightPath).Local.Ambiguous -ne 2) {throw 'one click for two targets'}
Assert-Timing ($right + $left) 'SameLocalSlot'
if ((& $scriptFile $leftPath $rightPath -RightFromEnd 2).Status -ne 'TimingSamplesReady') {throw 'history'}
Assert-Timing ($right -replace 'dispatch n=8','dispatch n=88') 'IncompleteTrace'
Assert-Timing ($right -replace 'corona-3.259','stock-1.12') 'CheckVersions'
Assert-Timing ($right -replace 'frame=300 clock=1','frame=300 clock=1' -replace 'ms=95000','ms=94795') 'NeedIsolatedMoves'
Assert-Timing $right 'TimingSamplesReady'
if ((& $scriptFile $rightPath).Local.TimeCandidates -ne 5) {throw 'single side'}
Assert-Timing ($right -replace 'button=left selection=stable','button=left selection=changed') 'NeedIsolatedMoves'
$one=(& $scriptFile $rightPath)
if ($one.Local.SelectionChanged -ne 5 -or $one.Local.Stable -ne 0 -or $one.Local.TimeCandidates) {throw 'selection clicks counted'}
Assert-Timing ($right -replace 'selection=stable','selection=empty') 'NeedIsolatedMoves'
Assert-Timing ($right -replace 'selection=stable','selection=unknown') 'NeedIsolatedMoves'
if ((& $scriptFile $rightPath).Local.Uncertain -ne 5) {throw 'uncertain counter'}
Assert-Timing ($right -notmatch 'choice seq=9 n=5') 'IncompleteTrace'
Assert-Timing ($right + 'link-probe: choice seq=9 n=5 button=left selection=stable') 'IncompleteTrace'
Assert-Timing ($right -replace 'flag=0 button=left','flag=0 button=right') 'CheckInputMode'
Assert-Timing ($right -replace 'button=left selection','button=right selection') 'IncompleteTrace'
Assert-Timing ($right -replace '2.7.1-linkprobe4','2.7.1-linkprobe3') 'CheckVersion'
$extra='link-probe: tap seq=9 n=6 prior=299 down=299 up=300 priorMs=94900 downMs=94910 upMs=94930 gapMs=10'
Assert-Timing ($right + $extra + 'link-probe: choice seq=9 n=6 button=left selection=changed') 'TimingSamplesReady'
Assert-Timing ($right + $extra + 'link-probe: choice seq=9 n=6 button=left selection=rapid') 'NeedIsolatedMoves'
Assert-Timing $right 'TimingSamplesReady'
Set-Content -LiteralPath $rightPath -Value ($right -replace 'schema=4','schema=3') -Encoding ascii
$rejected=$false
try { $null=& $scriptFile $leftPath $rightPath } catch { $rejected=$_.Exception.Message -like '*No such linkprobe4*' }
if (!$rejected) { throw 'schema 3 was accepted' }
Write-Host 'PASS: classic paired timing, selection filtering, uncertain samples, held inputs, schemas, mixed builds and trace integrity'
