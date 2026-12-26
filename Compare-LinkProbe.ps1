# Local, read-only analysis of linkprobe2 schema 2 logs. Compare one match only.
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
            } elseif ($line -match '^link-probe: match-begin seq=(\d+) local=(-?\d+) schema=2\b') {
                $run=[ordered]@{
                    Version=$version; Build=$buildTag; Environment=$envName
                    Seq=[int]$Matches[1]; Local=[int]$Matches[2]; Client='unknown'
                    Installed=0; Expected=0; Truncated=$false; Counters=@{}
                    Stages=@{append=0;chain=0;collect=0;route=0;dispatch=0}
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
            } elseif ($line -match '^link-probe: move ') {
                if ($line -notmatch '^link-probe: move seq=(\d+) stage=(append|chain|collect|route|dispatch) n=(\d+) frame=(\d+) clock=([01]) index=(\d+) kind=(214|215) key=([a-f0-9]{16}) ch1=(\d+) send=(\d+) recv=(\d+)$') {
                    $run.IncompleteLines++
                    continue
                }
                if ([int]$Matches[1] -ne $run.Seq) {continue}
                $stage=$Matches[2]
                $run.Stages[$stage]++
                if ($run.Stages[$stage] -ne [int]$Matches[3]) {$run.IncompleteLines++}
                $run.Events.Add([pscustomobject]@{
                    Stage=$stage; Order=[int]$Matches[3]; Frame=[long]$Matches[4]; Clock=($Matches[5] -eq '1')
                    Slot=[int]$Matches[6]; Key=($Matches[6]+'-'+$Matches[7]+'-'+$Matches[8])
                    Channel=[long]$Matches[9]; Sent=[long]$Matches[10]; Received=[long]$Matches[11]
                })
            }
        }
    } finally { $reader.Dispose() }
    if ($history.Count -lt $FromEnd) {throw "No such linkprobe2 schema=2 match in $path (from end $FromEnd)"}
    $history[0]
}

function Get-ProbeOverview($Run) {
    $c=$Run.Counters
    [pscustomobject][ordered]@{
        Version=$Run.Version; Build=$Run.Build; Environment=$Run.Environment; Client=$Run.Client
        Seq=$Run.Seq; Local=$Run.Local; Installed="$($Run.Installed)/$($Run.Expected)"
        Truncated=$Run.Truncated; IncompleteLines=$Run.IncompleteLines
        PlayerAppend=$Run.Stages.append; PlayerChain=$Run.Stages.chain
        AtCollector=$Run.Stages.collect; AtRoute=$Run.Stages.route; AtDispatch=$Run.Stages.dispatch
        CollectCalls=$c['collect-call']; CollectTail=$c['collect-tail']; Collector=$c['collect-entry']
        ChannelCall=$c['channel-call']; Channel1=$c['channel1']; SendCalls=$c['send-call']
        PerMessage=$c['permsg']; OtherSend=$c['altsend']; Callback=$c['callback']
        Packet=$c['packet']; Batch=$c['batch']; Enqueue=$c['enqueue']; OtherChannels=$c['otherch']
        PlayerRoute=$c['player-route']; Dispatch=$c['dispatch']; Inbound=$c['inbound']
    }
}

function Get-ProbeIndex($Run,[string]$Stage) {
    $index=@{}
    foreach ($e in $Run.Events) {
        if ($e.Stage -ne $Stage) {continue}
        if (!$index.ContainsKey($e.Key)) {$index[$e.Key]=[Collections.Generic.List[object]]::new()}
        $index[$e.Key].Add($e)
    }
    $index
}

# These are temporal windows, not packet-level attribution. A player can
# generate other traffic during the same interval. Never label them proof.
function Get-ProbeWindows($A,$B,$Compared) {
    $windows=[Collections.Generic.List[object]]::new()
    foreach ($side in @('Left','Right')) {
        if ($side -eq 'Left') {$sender=$A; $peer=$B}
        else {$sender=$B; $peer=$A}
        $src=Get-ProbeIndex $sender $Compared.Stage
        $dst=Get-ProbeIndex $peer $Compared.Stage
        $collect=Get-ProbeIndex $sender 'collect'
        $append=Get-ProbeIndex $peer 'append'
        $chain=Get-ProbeIndex $peer 'chain'
        foreach ($row in $Compared.Rows) {
            if ($row.Slot -ne $sender.Local) {continue}
            $key=$row.Key
            $end=$src[$key][0]; $other=$dst[$key][0]
            $first=$null; $added=$null
            if ($collect.ContainsKey($key)) {
                foreach ($c in $collect[$key]) {
                    if ($c.Clock -and $c.Frame -le $end.Frame -and
                        $c.Channel -le $end.Channel -and $c.Sent -le $end.Sent) {
                        $first=$c
                        break
                    }
                }
            }
            foreach ($queue in @($append,$chain)) {
                if (!$queue.ContainsKey($key)) {continue}
                foreach ($e in $queue[$key]) {
                    if ($e.Clock -and $e.Frame -le $other.Frame -and
                        (!$added -or $e.Frame -lt $added.Frame)) {$added=$e}
                }
            }
            $windows.Add([pscustomobject][ordered]@{
                Sender=$side; Slot=$row.Slot; Key=$key; EndStage=$Compared.Stage
                CollectFrame=$first.Frame; LocalEndFrame=$end.Frame
                Channel1Delta=if ($first) {$end.Channel-$first.Channel} else {$null}
                SendDelta=if ($first) {$end.Sent-$first.Sent} else {$null}
                PeerQueueFrame=$added.Frame; PeerEndFrame=$other.Frame
                PeerEnqueueCount=$other.Received
            })
        }
    }
    $windows.ToArray()
}

function Compare-ProbeStage($A,$B,[string]$Stage) {
    $l=Get-ProbeIndex $A $Stage
    $r=Get-ProbeIndex $B $Stage
    $keys=@($l.Keys)+@($r.Keys) | Sort-Object -Unique
    $rows=[Collections.Generic.List[object]]::new()
    $onlyA=0; $onlyB=0; $ambiguous=0; $unclocked=0; $diff=0; $fromA=0; $fromB=0
    foreach ($k in $keys) {
        if (!$l.ContainsKey($k)) {$onlyB++;continue}
        if (!$r.ContainsKey($k)) {$onlyA++;continue}
        if ($l[$k].Count -ne 1 -or $r[$k].Count -ne 1) {$ambiguous++;continue}
        $x=$l[$k][0]; $y=$r[$k][0]
        if (!$x.Clock -or !$y.Clock) {$unclocked++;continue}
        if ($x.Frame -ne $y.Frame) {$diff++}
        if ($x.Slot -eq $A.Local) {$fromA++}
        if ($x.Slot -eq $B.Local) {$fromB++}
        $rows.Add([pscustomobject][ordered]@{
            Key=$k; Slot=$x.Slot; LeftFrame=$x.Frame; RightFrame=$y.Frame
            Delta=$y.Frame-$x.Frame; LeftOrder=$x.Order; RightOrder=$y.Order
            LeftChannel=$x.Channel; LeftSend=$x.Sent; LeftReceive=$x.Received
            RightChannel=$y.Channel; RightSend=$y.Sent; RightReceive=$y.Received
        })
    }
    $inOrder=@($rows | Sort-Object LeftOrder)
    $reordered=$false
    for ($i=1;$i -lt $inOrder.Count;$i++) {
        if ($inOrder[$i].RightOrder -lt $inOrder[$i-1].RightOrder) {$reordered=$true;break}
    }
    [pscustomobject][ordered]@{
        Stage=$Stage; Pairs=$rows.Count; FromLeft=$fromA; FromRight=$fromB
        LeftOnly=$onlyA; RightOnly=$onlyB; Repeated=$ambiguous; MissingClock=$unclocked
        DifferentFrame=$diff; DifferentOrder=$reordered; Rows=$inOrder
    }
}

$a=Read-ProbeMatch $Left $LeftFromEnd
if (!$Right) {Get-ProbeOverview $a;return}
$b=Read-ProbeMatch $Right $RightFromEnd
$route=Compare-ProbeStage $a $b 'route'
$dispatch=Compare-ProbeStage $a $b 'dispatch'
$comparison=if ($dispatch.Pairs) {$dispatch} else {$route}
$windows=@(Get-ProbeWindows $a $b $comparison)
$positive=@($windows | Where-Object {
    $_.Channel1Delta -gt 0 -and $_.SendDelta -gt 0 -and $null -ne $_.PeerQueueFrame
}).Count
$status=if ($a.Local -lt 2 -or $b.Local -lt 2 -or $a.Local -ge 20 -or $b.Local -ge 20) {'UnknownPlayer'}
    elseif ($a.Local -eq $b.Local) {'SameLocalSlot'}
    elseif ($a.Version -ne '2.7.1-linkprobe2' -or $a.Version -ne $b.Version -or
            $a.Environment -eq 'unknown' -or $a.Environment -ne $b.Environment -or
            $a.Client -eq 'unknown' -or $a.Client -ne $b.Client) {'CheckVersions'}
    elseif ($a.Expected -ne 34 -or $b.Expected -ne 34 -or
            $a.Installed -ne $a.Expected -or $b.Installed -ne $b.Expected) {'PartialCoverage'}
    elseif ($a.Truncated -or $b.Truncated -or $a.IncompleteLines -or $b.IncompleteLines) {'IncompleteTrace'}
    elseif ($dispatch.DifferentFrame -or $dispatch.DifferentOrder) {'DispatchDiffers'}
    elseif (!$dispatch.Pairs -and $route.Pairs) {'RouteOnly'}
    elseif (!$dispatch.Pairs) {'NoDispatchPairs'}
    elseif ($dispatch.MissingClock -or $dispatch.Repeated -or $dispatch.LeftOnly -or $dispatch.RightOnly) {'IncompletePairs'}
    elseif ($dispatch.FromLeft -lt 3 -or $dispatch.FromRight -lt 3) {'NeedMoreMoves'}
    else {'DispatchSamplesAligned'}
[pscustomobject][ordered]@{
    Status=$status; Left=Get-ProbeOverview $a; Right=Get-ProbeOverview $b
    Route=$route; Dispatch=$dispatch
    Channel1Windows=$windows; WindowsWithTrafficAndPeerQueue=$positive
    Scope='Matched native movement observations only. Channel counters are circumstantial. No game CRC verdict.'
}
