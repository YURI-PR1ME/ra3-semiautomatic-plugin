# Local, read-only analysis of linkprobe4 schema 4 logs. Compare one match only.
# Pipe the result to ConvertTo-Json -Depth 6 to save an expanded report.
[CmdletBinding()]
param(
    [Parameter(Position=0)][string]$Left=(Join-Path $PSScriptRoot 'adjutant.log'),
    [Parameter(Position=1)][string]$Right,
    [ValidateRange(1,10000)][int]$LeftFromEnd=1,
    [ValidateRange(1,10000)][int]$RightFromEnd=1
)
$ErrorActionPreference='Stop'

function Read-ProbeMatch([string]$FileName,[int]$FromEnd) {
    $path=(Get-Item -LiteralPath $FileName).FullName
    $history=[Collections.Generic.List[object]]::new()
    $run=$null
    $version=$envName=$buildTag='unknown'
    $stream=[IO.File]::Open($path,'Open','Read','ReadWrite,Delete')
    $reader=[IO.StreamReader]::new($stream)
    try {
        while ($null -ne ($line=$reader.ReadLine())) {
            if ($line -match '^RA3 Adjutant v(\S+) \(([^)]+)\) loaded') {
                $run=$null
                $version=$Matches[1]
                $buildTag=$Matches[2]
                $envName='unknown'
            } elseif ($line -match '^compat: phase=match seq=\d+ env=(\S+)') {
                $envName=$Matches[1]
                $run=$null
            } elseif ($line -match '^link-probe: match-begin seq=(\d+) local=(-?\d+) schema=4\b') {
                $classic=$line.Contains(' button=left')
                $run=[ordered]@{
                    Version=$version; Build=$buildTag; Environment=$envName
                    Seq=[int]$Matches[1]; Local=[int]$Matches[2]; Client='unknown'
                    Installed=0; Expected=0; Truncated=$false; Counters=@{}
                    Stages=@{append=0;chain=0;collect=0;route=0;dispatch=0}
                    Classic=$classic; Choices=0
                    Cancelled=0; Taps=[Collections.Generic.List[object]]::new()
                    IncompleteLines=0; Events=[Collections.Generic.List[object]]::new()
                }
                $history.Add($run)
                if ($history.Count -gt $FromEnd) {$history.RemoveAt(0)}
            } elseif (!$run) { continue }
            elseif ($line -match '^link-probe: match seq=(\d+) client=(\S+) installed=(\d+)/(\d+)') {
                if ([int]$Matches[1] -ne $run.Seq) {continue}
                $run.Client=$Matches[2]; $run.Installed=[int]$Matches[3]; $run.Expected=[int]$Matches[4]
            } elseif ($line -match '^link-probe: coverage-lost seq=(\d+) installed=(\d+)/(\d+)') {
                if ([int]$Matches[1] -eq $run.Seq) {$run.Installed=[int]$Matches[2]}
            } elseif ($line -match '^link-probe: summary ') {
                foreach ($item in [regex]::Matches($line,'(?:^| )([a-z0-9-]+)=(-?\d+)(?= |$)')) {
                    $run.Counters[$item.Groups[1].Value]=[long]$item.Groups[2].Value
                }
            } elseif ($line -match '^link-probe: truncated seq=(\d+) ') {
                if ([int]$Matches[1] -eq $run.Seq) {$run.Truncated=$true}
            } elseif ($line -match '^link-probe: cancelled seq=(\d+) total=(\d+)') {
                if ([int]$Matches[1] -eq $run.Seq) {$run.Cancelled=[int]$Matches[2]}
            } elseif ($line -match '^link-probe: tap ') {
                if ($line -notmatch '^link-probe: tap seq=(\d+) n=(\d+) prior=(\d+) down=(\d+) up=(\d+) priorMs=(\d+) downMs=(\d+) upMs=(\d+) gapMs=(\d+)$') {
                    $run.IncompleteLines++; continue
                }
                if ([int]$Matches[1] -ne $run.Seq) {continue}
                $tap=[pscustomobject]@{
                    Id=[int]$Matches[2]; Prior=[long]$Matches[3]; Down=[long]$Matches[4]; Up=[long]$Matches[5]
                    PriorMs=[long]$Matches[6]; DownMs=[long]$Matches[7]; UpMs=[long]$Matches[8]
                    GapMs=[long]$Matches[9]; Uses=0; Selection="pending"
                }
                if ($tap.Id -ne $run.Taps.Count+1 -or $tap.Prior -lt 1 -or $tap.Prior -gt $tap.Down -or
                    $tap.Down -gt $tap.Up -or $tap.PriorMs -gt $tap.DownMs -or $tap.DownMs -gt $tap.UpMs -or
                    $tap.UpMs-$tap.DownMs -gt 450 -or $tap.GapMs -gt 80 -or
                    $tap.DownMs-$tap.PriorMs -gt $tap.GapMs -or
                    ($run.Taps.Count -and $tap.DownMs -lt $run.Taps[-1].UpMs)) {
                    $run.IncompleteLines++
                }
                $run.Taps.Add($tap)
            } elseif ($line -match '^link-probe: choice ') {
                if ($line -notmatch '^link-probe: choice seq=(\d+) n=(\d+) button=left selection=(stable|changed|empty|unknown|rapid)$') {
                    $run.IncompleteLines++; continue
                }
                if ([int]$Matches[1] -ne $run.Seq) {continue}
                $n=[int]$Matches[2]
                if ($n -lt 1 -or $n -gt $run.Taps.Count -or $run.Taps[$n-1].Id -ne $n -or
                    $run.Taps[$n-1].Selection -ne 'pending') {
                    $run.IncompleteLines++; continue
                }
                $run.Taps[$n-1].Selection=$Matches[3]
                $run.Choices++
            } elseif ($line -match '^link-probe: move ') {
                if ($line -notmatch '^link-probe: move seq=(\d+) stage=(append|chain|collect|route|dispatch) n=(\d+) frame=(\d+) clock=([01]) index=(\d+) kind=(214|215) key=([a-f0-9]{16}) ch1=(\d+) send=(\d+) recv=(\d+) ms=(\d+)$') {
                    $run.IncompleteLines++
                    continue
                }
                if ([int]$Matches[1] -ne $run.Seq) {continue}
                $stage=$Matches[2]
                $run.Stages[$stage]++
                if ($run.Stages[$stage] -ne [int]$Matches[3]) {$run.IncompleteLines++}
                $run.Events.Add([pscustomobject]@{
                    Stage=$stage; Order=[int]$Matches[3]; Frame=[long]$Matches[4]; Clock=($Matches[5] -eq '1')
                    Ms=[long]$Matches[12]; Kind=$Matches[7]; Slot=[int]$Matches[6]; Key=($Matches[6]+'-'+$Matches[7]+'-'+$Matches[8])
                    Channel=[long]$Matches[9]; Sent=[long]$Matches[10]; Received=[long]$Matches[11]
                })
            }
        }
    } finally { $reader.Dispose() }
    if ($history.Count -lt $FromEnd) {throw "No such linkprobe4 schema=4 match in $path (from end $FromEnd)"}
    $history[0]
}


# A press is bounded by the last up sample and the first down sample.
# Accept only one-to-one candidates. A burst can never "borrow" a tap from
# another order. All milliseconds refer to one machine and one match.
function Get-TimingSide($Run) {
    $groups=@{}
    $links=@{}
    $ground=0
    foreach ($event in $Run.Events) {
        $id=$event.Key
        if (!$groups.ContainsKey($id)) {
            $groups[$id]=@{append=@();chain=@();collect=@();route=@();dispatch=@()}
        }
        $groups[$id][$event.Stage]+=$event
        if ($event.Stage -ne 'append' -or $event.Slot -ne $Run.Local -or $event.Kind -ne '214') {continue}
        $ground++
        $possible=[Collections.Generic.List[object]]::new()
        foreach ($tap in $Run.Taps) {
            if ($event.Ms -lt $tap.PriorMs) {break}
            if ($event.Ms-$tap.DownMs -gt 1500) {continue}
            if ($event.Clock -and ($event.Frame -lt $tap.Prior -or $event.Frame-$tap.Down -gt 30)) {continue}
            # A changed or empty selection cannot be a stable ground click.
            # Unreadable or rapid clicks remain competitors to prevent false pairs.
            if ($tap.Selection -in @('changed','empty')) {continue}
            $tap.Uses++
            $possible.Add($tap)
        }
        $links[$id]=$possible.ToArray()
    }
    $rows=@{}
    $problems=0; $untimed=0; $ambiguous=0
    foreach ($id in $groups.Keys) {
        $g=$groups[$id]
        if (!$g.append.Count -and !$g.dispatch.Count -and !$g.route.Count -and !$g.collect.Count) {continue}
        $app=$g.append[0]; $col=$g.collect[0]; $route=$g.route[0]; $disp=$g.dispatch[0]
        $fault=$null
        foreach ($stage in @('append','collect','route','dispatch')) {
            if ($g[$stage].Count -gt 1) {$fault="Repeated-$stage";break}
            if (!$g[$stage].Count) {$fault="Missing-$stage";break}
            if (!$g[$stage][0].Clock) {$fault="NoClock-$stage";break}
        }
        if (!$fault -and ($app.Frame -gt $col.Frame -or $col.Frame -gt $route.Frame -or
            $route.Frame -gt $disp.Frame -or $app.Ms -gt $col.Ms -or $col.Ms -gt $route.Ms -or $route.Ms -gt $disp.Ms)) {
            $fault='NonMonotonic'
        }
        if ($fault) {$problems++}
        $why='PeerOrOtherKind'
        $press=$null
        if ($links.ContainsKey($id)) {
            $choices=$links[$id]
            if ($fault) {$why=$fault}
            elseif (!$choices.Count) {$why='NoNearbyTap';$untimed++}
            elseif ($choices.Count -ne 1 -or $choices[0].Uses -ne 1) {$why='Ambiguous';$ambiguous++}
            elseif ($choices[0].Selection -ne 'stable') {$why='SelectionUncertain';$untimed++}
            elseif ($choices[0].DownMs -gt $app.Ms -or $choices[0].Down -gt $app.Frame) {
                $why='AppendBeforeSample';$untimed++
            } else {$why='UniqueCandidate';$press=$choices[0]}
        }
        $chain=if ($g.chain.Count -eq 1 -and $g.chain[0].Clock) {$g.chain[0]} else {$null}
        $rows[$id]=[pscustomobject][ordered]@{
            Key=$id; Slot=[int]($id.Split('-')[0]); Fault=$fault; Reason=$why
            Tap=$press.Id; DownFrame=$press.Down; UpFrame=$press.Up; GapMs=$press.GapMs
            ChainFrame=$chain.Frame; AppendFrame=$app.Frame; CollectFrame=$col.Frame
            RouteFrame=$route.Frame; DispatchFrame=$disp.Frame
            AppendOrder=$app.Order; DispatchOrder=$disp.Order
            MinFrames=if ($press) {$app.Frame-$press.Down}
            MaxFrames=if ($press) {$app.Frame-$press.Prior}
            MinMs=if ($press) {$app.Ms-$press.DownMs}
            MaxMs=if ($press) {$app.Ms-$press.PriorMs}
            UpToAppendFrames=if ($press) {$app.Frame-$press.Up}
            UpToAppendMs=if ($press) {$app.Ms-$press.UpMs}
            DispatchFromDown=if ($press) {$disp.Frame-$press.Down}
            QueueFrames=if (!$fault) {$disp.Frame-$app.Frame}
            ChainToAppend=if (!$fault -and $chain) {$app.Frame-$chain.Frame}
        }
    }
    $timed=@($rows.Values | Where-Object Reason -eq 'UniqueCandidate' | Sort-Object AppendOrder)
    $c=$Run.Counters
    $info=[pscustomobject][ordered]@{
        Version=$Run.Version; Build=$Run.Build; Environment=$Run.Environment; Client=$Run.Client
        Seq=$Run.Seq; Local=$Run.Local; Installed="$($Run.Installed)/$($Run.Expected)"
        Truncated=$Run.Truncated; IncompleteLines=$Run.IncompleteLines
        Button=if ($Run.Classic) {'left'} else {'unknown'}
        Stable=@($Run.Taps | Where-Object {$_.Selection -eq 'stable'}).Count
        SelectionChanged=@($Run.Taps | Where-Object {$_.Selection -eq 'changed'}).Count
        NoOwnedSelection=@($Run.Taps | Where-Object {$_.Selection -eq 'empty'}).Count
        Uncertain=@($Run.Taps | Where-Object {$_.Selection -in @('unknown','rapid','pending')}).Count
        Taps=$Run.Taps.Count; Cancelled=$Run.Cancelled; LocalGround=$ground
        TimeCandidates=$timed.Count; Ambiguous=$ambiguous; Untimed=$untimed; ProblemKeys=$problems
        Append=$Run.Stages.append; Chain=$Run.Stages.chain; Collect=$Run.Stages.collect
        Route=$Run.Stages.route; Dispatch=$Run.Stages.dispatch
        Channel1=$c['channel1']; Sends=$c['send-call']; Enqueue=$c['enqueue']
    }
    [pscustomobject]@{Info=$info;Rows=$rows;Timed=$timed}
}

function Get-TraceProblem($Run) {
    if ($Run.Version -ne '2.7.1-linkprobe4' -or $Run.Environment -eq 'unknown' -or
        $Run.Client -eq 'unknown' -or $Run.Build -eq 'unknown') {return 'CheckVersion'}
    if ($Run.Local -lt 2 -or $Run.Local -ge 20) {return 'UnknownPlayer'}
    if ($Run.Installed -ne 34 -or $Run.Expected -ne 34) {return 'PartialCoverage'}
    if (!$Run.Classic) {return 'CheckInputMode'}
    if ($Run.Truncated -or $Run.IncompleteLines -or $Run.Choices -ne $Run.Taps.Count) {return 'IncompleteTrace'}
}

$first=Read-ProbeMatch $Left $LeftFromEnd
$A=Get-TimingSide $first
$problem=Get-TraceProblem $first
if (!$Right) {
    [pscustomobject][ordered]@{
        Status=if ($problem) {$problem} else {'SingleSide'}
        Local=$A.Info; Timing=$A.Timed
        Rows=@($A.Rows.Values | Sort-Object AppendOrder)
    }
    return
}
$second=Read-ProbeMatch $Right $RightFromEnd
$B=Get-TimingSide $second
if (!$problem) {$problem=Get-TraceProblem $second}
if (!$problem -and $first.Local -eq $second.Local) {$problem='SameLocalSlot'}
if (!$problem -and ($first.Environment -ne $second.Environment -or
    $first.Client -ne $second.Client -or $first.Build -ne $second.Build)) {$problem='CheckVersions'}
$keys=@($A.Rows.Keys)+@($B.Rows.Keys) | Sort-Object -Unique
$pairs=[Collections.Generic.List[object]]::new()
$excluded=[Collections.Generic.List[object]]::new()
foreach ($id in $keys) {
    $x=$A.Rows[$id]; $y=$B.Rows[$id]
    if (!$x -or !$y -or $x.Fault -or $y.Fault) {
        $excluded.Add([pscustomobject]@{
            Key=$id; Left=if (!$x) {'NotObserved'} else {$x.Fault}
            Right=if (!$y) {'NotObserved'} else {$y.Fault}
        })
        continue
    }
    $origin=if ($x.Slot -eq $first.Local) {'Left'} elseif ($x.Slot -eq $second.Local) {'Right'} else {'Other'}
    $src=if ($origin -eq 'Left') {$x} elseif ($origin -eq 'Right') {$y} else {$null}
    $pairs.Add([pscustomobject][ordered]@{
        Key=$id; Sender=$origin; Slot=$x.Slot; Timing=$src.Reason; Tap=$src.Tap
        DownFrame=$src.DownFrame; UpFrame=$src.UpFrame; GapMs=$src.GapMs
        LeftChain=$x.ChainFrame; RightChain=$y.ChainFrame
        LeftAppend=$x.AppendFrame; RightAppend=$y.AppendFrame
        LeftDispatch=$x.DispatchFrame; RightDispatch=$y.DispatchFrame
        AppendDelta=$y.AppendFrame-$x.AppendFrame; CollectDelta=$y.CollectFrame-$x.CollectFrame
        RouteDelta=$y.RouteFrame-$x.RouteFrame; DispatchDelta=$y.DispatchFrame-$x.DispatchFrame
        LeftOrder=$x.DispatchOrder; RightOrder=$y.DispatchOrder
        LeftAppendOrder=$x.AppendOrder; RightAppendOrder=$y.AppendOrder
        MinFrames=$src.MinFrames; MaxFrames=$src.MaxFrames; MinMs=$src.MinMs; MaxMs=$src.MaxMs
        UpToAppendFrames=$src.UpToAppendFrames; UpToAppendMs=$src.UpToAppendMs
        QueueFrames=$src.QueueFrames; ChainToAppend=$src.ChainToAppend
    })
}
$ordered=@($pairs | Sort-Object LeftOrder)
$reordered=$false
for ($i=1;$i -lt $ordered.Count;$i++) {
    if ($ordered[$i].RightOrder -le $ordered[$i-1].RightOrder) {$reordered=$true;break}
}
$queueOrder=@($pairs | Sort-Object LeftAppendOrder)
for ($i=1;$i -lt $queueOrder.Count;$i++) {
    if ($queueOrder[$i].RightAppendOrder -le $queueOrder[$i-1].RightAppendOrder) {$reordered=$true;break}
}
$diff=@($ordered|Where-Object {$_.AppendDelta -or $_.DispatchDelta -or $_.CollectDelta -or $_.RouteDelta})
$fromA=@($ordered | Where-Object {$_.Sender -eq 'Left' -and $_.Timing -eq 'UniqueCandidate'})
$fromB=@($ordered | Where-Object {$_.Sender -eq 'Right' -and $_.Timing -eq 'UniqueCandidate'})
$status=if ($problem) {$problem}
    elseif (!$ordered.Count) {'NoComparableMoves'}
    elseif ($reordered -or $diff.Count) {'StageDifference'}
    elseif ($excluded.Count) {'PartialPairs'}
    elseif ($fromA.Count -lt 5 -or $fromB.Count -lt 5) {'NeedIsolatedMoves'}
    else {'TimingSamplesReady'}
[pscustomobject][ordered]@{
    Status=$status; Left=$A.Info; Right=$B.Info
    Pairs=$ordered.Count; LeftCandidates=$fromA.Count; RightCandidates=$fromB.Count
    DifferentFrames=$diff.Count; DifferentOrder=$reordered; ExcludedKeys=$excluded.Count
    Rows=$ordered; Excluded=$excluded.ToArray()
    Scope='Classic left-click time candidates only. Check match identity. Milliseconds refer to one sender only, not latency or proof of causation.'
}
