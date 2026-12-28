$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$tool=Join-Path $root 'Compare-Merge.ps1'
$dir=Join-Path $root 'build/merge-report'
New-Item -ItemType Directory -Path $dir -Force | Out-Null
$left=Join-Path $dir 'a.log'
$right=Join-Path $dir 'b.log'
function New-MergedLog([int]$local, [bool]$disabled=$false) {
    $mask=if ($disabled) {'00004'} else {'0000C'}
    $code=if ($disabled) {'013'} else {'113'}
    $mine=if ($local -eq 2) {'102'} else {$code}
    'RA3 Online Adjutant v2.9.0-online-merge2 (steam-2012) loaded'
    "online: merge-begin seq=1 env=corona-3.259"
    "online: match-begin seq=1 env=corona-3.259 code=$mine"
    "online: targets seq=1 local=$local slots=[2,3] count=2"
    "online: merge-commit seq=1 stage=pre-team frame=0 frameValid=1 tag=abcdefghijk generation=1 closed=1 mask=0000C enabled=$mask"
    foreach ($i in 2,3) {
        $value=if ($i -eq 2) {'102'} else {$code}
        "online: config-slot seq=1 stage=pre-team slot=$i code=$value"
        "online: merge-slot seq=1 slot=$i version=1 identity=Anon$i"
    }
    foreach ($i in 2,3) {
        if ($i -eq 3 -and $disabled) {continue}
        "online: merge-create seq=1 slot=$i frame=0 frameValid=1"
        "online: create seq=1 slot=$i player=ABC ai=BCD mgr=BC0 difficulty=$i"
    }
    "online: ready seq=1 local=$local slots=[2,3] count=2"
    "online: team-check seq=1 frame=1 slot=2 status=ok"
    if (!$disabled) { "online: team-check seq=1 frame=1 slot=3 status=ok" }
    "online: dispatch seq=1 frame=123 slot=2 group=81 count=1 ids=[123]"
    "online: apply seq=1 slot=2 action=release changed=1 failed=0 expired=0"
    if ($local -eq 2) { "online: task-input seq=1 frame=130 slot=2 op=4 tag=71C00014 extra=0" }
    "online: task-click seq=1 frame=135 slot=2 op=4 tag=71C00014 applied=1 picked=0 trace=00000000"
    "online: task-target seq=1 frame=145 slot=2 op=4 kind=214 started=1 phase=5 notice=0 target=0 xyz=41400000,41000000,00000000 members=1 trace=00000007"
    "online: task-post seq=1 frame=146 slot=2 kind=218 members=1 trace=00000007 ok=1"
    "online: task-deliver seq=1 frame=147 slot=2 kind=218 eligible=1 filled=1 trace=00000007"
    "online: audit seq=1 frame=300 slot=2 messages=12 groups=5 trace=AABBCCDD"
}
function Test-Compare($a,$b,$expect) {
    Set-Content -Encoding ascii -LiteralPath $left -Value $a
    Set-Content -Encoding ascii -LiteralPath $right -Value $b
    try { $actual=(& $tool $left $right).Verdict }
    catch { $actual=$_.Exception.Message }
    if ($actual -notlike $expect) { throw "Expected $expect got $actual" }
}
$one=@(New-MergedLog 2)
$two=@(New-MergedLog 3)
Test-Compare $one $two 'MatchedObservedRecords'
Test-Compare $one ($two -replace 'Anon3','Anon2') 'Different player*'
Test-Compare $one ($two -replace 'status=ok','status=missing-manual') 'Team not ready*'
Test-Compare $one ($two -replace 'expired=0','expired=1') 'Review round*'
Test-Compare $one ($two -replace 'abcdefghijk','abCdefghijk') 'Different rooms*'
Test-Compare $one ($two -replace 'frame=145','frame=144') 'Different Tasks*'
Test-Compare $one ($two -replace '41400000','41400001') 'Different Tasks*'
Test-Compare $one ($two -replace 'filled=1','filled=0') 'Different Tasks*'
Test-Compare $one ($two -notmatch 'task-deliver') 'Incomplete tactical*'
Test-Compare ($one -notmatch 'task-click') $two 'Incomplete tactical*'
Test-Compare $one ($two -replace 'frame=123','frame=124') 'Different Events*'
Test-Compare $one ($two -replace 'trace=AABBCCDD','trace=AABBCCDA') 'Audit mismatch*'
Test-Compare $one ($two -notmatch 'merge-create') 'Creation differs*'
Test-Compare ($one+@(New-MergedLog 2 $true)) ($two+@(New-MergedLog 3 $true)) 'MatchedObservedRecords'
if ((& $tool $left $right -FromEnd 2).Created -ne '2,3') {throw 'Wrong round selected'}
$report=& $tool $left $right
if ($report.TaskClicks -ne 1 -or $report.TaskTargets -ne 1 -or $report.TaskDelivered -ne 1 -or $report.AwaitingTarget) {throw 'Missing task data'}
Write-Host 'PASS: tactical clicks, targets, mismatched coordinates, pending and delivered commands'
Write-Host 'PASS: merge report, mismatched profiles, partial creation, disabled, expired inputs, event timing, audit and multiple games'
