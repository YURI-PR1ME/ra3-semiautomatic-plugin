# Compare the latest round in two logs from the same two-player match.
[CmdletBinding()]
param(
    [Parameter(Position=0)][string]$Left=(Join-Path $PSScriptRoot 'adjutant.log'),
    [Parameter(Position=1)][string]$Right,
    [ValidateRange(1,10000)][int]$LeftFromEnd=1,
    [ValidateRange(1,10000)][int]$RightFromEnd=1
)
$ErrorActionPreference='Stop'

function Read-PingRound([string]$FileName,[int]$FromEnd) {
    $history=[Collections.Generic.List[object]]::new()
    $path=(Get-Item -LiteralPath $FileName).FullName
    $reader=[IO.StreamReader]::new([IO.File]::Open($path,'Open','Read','ReadWrite,Delete'))
    $version=$environment=''
    $round=$null
    try {
        while ($null -ne ($line=$reader.ReadLine())) {
            if ($line -match '^RA3 Adjutant v(\S+) ') {
                $round=$null
                $version=$Matches[1]
                $environment=''
            } elseif ($line -match '^compat: phase=match seq=(\d+) env=(\S+)') {
                $round=$null
                $environment=$Matches[2]
            } elseif ($line -match '^link-probe: match-begin ') {
                $round=$null
                if ($version -eq '2.7.1-linkprobe5' -and
                    $line -match '^link-probe: match-begin seq=(\d+) local=(-?\d+) schema=5 .* group=9$') {
                    $round=[pscustomobject]@{
                        Seq=[int]$Matches[1]; Local=[int]$Matches[2]; Environment=$environment
                        Client=''; Coverage=$false; Bad=$false; Duplicate=$false
                        Events=[Collections.Generic.List[object]]::new()
                        Appends=0; OtherGroups=[Collections.Generic.List[int]]::new()
                    }
                }
                $history.Add($round)
                if ($history.Count -gt $FromEnd) { $history.RemoveAt(0) }
            } elseif (!$round) { continue }
            elseif ($line -match '^link-probe: match seq=(\d+) client=(\S+) installed=(\d+/\d+)') {
                if ([int]$Matches[1] -ne $round.Seq) {continue}
                $round.Client=$Matches[2]
                $round.Coverage=$Matches[3] -eq '34/34'
            } elseif ($line -match '^link-probe: coverage-lost seq=(\d+)\b') {
                if ([int]$Matches[1] -eq $round.Seq) { $round.Coverage=$false }
            } elseif ($line -match '^link-probe: (?:team|ping)-invalid ') {
                $round.Bad=$true
            } elseif ($line -match '^link-probe: team seq=(\d+) stage=(append|dispatch) .* group=(\d+)$') {
                if ([int]$Matches[1] -ne $round.Seq) {continue}
                if ($Matches[2] -eq 'append' -and $Matches[3] -eq '9') { $round.Appends++ }
                if ($Matches[2] -eq 'dispatch') { $round.OtherGroups.Add([int]$Matches[3]) }
            } elseif ($line -match '^link-probe: ping\b') {
                if ($line -notmatch '^link-probe: ping seq=(\d+) n=(\d+) stage=dispatch frame=(\d+) clock=1 index=(\d+) group=9 event=ADJ_PING$') {
                    $round.Bad=$true
                    continue
                }
                $n=[int]$Matches[2]
                $frame=[long]$Matches[3]
                $sender=[int]$Matches[4]
                $events=$round.Events
                if ([int]$Matches[1] -ne $round.Seq -or $n -ne ($events.Count+1) -or
                    $frame -lt 1 -or $sender -lt 2 -or $sender -ge 20 -or
                    ($events.Count -and $events[-1].Frame -gt $frame)) { $round.Bad=$true }
                for ($i=$events.Count-1; $i -ge 0 -and $events[$i].Frame -eq $frame; $i--) {
                    if ($events[$i].Sender -eq $sender) { $round.Duplicate=$true; break }
                }
                $events.Add([pscustomobject]@{Sender=$sender; Frame=$frame})
            }
        }
    } finally { $reader.Dispose() }
    if ($history.Count -lt $FromEnd -or !$history[0]) {throw "Expected a LinkProbe5 round with group 9 in $path"}
    return $history[0]
}

function Get-PingVerdict($a,$b) {
    foreach ($round in @($a,$b)) {
        if (!$round) {continue}
        if (!$round.Coverage) {return 'PartialCoverage'}
        if ($round.Bad -or $round.Local -lt 2 -or $round.Local -ge 20) {return 'IncompleteTrace'}
        if ($round.Duplicate) {return 'Duplicate'}
    }
    if (!$b) {return 'SingleLog'}
    if ($a.Local -eq $b.Local) {return 'SameLocalSlot'}
    if (!$a.Environment -or $a.Environment -ne $b.Environment -or $a.Client -ne $b.Client) {
        return 'EnvironmentMismatch'
    }
    if ($a.Events.Count -ne $b.Events.Count) {return 'CountDifference'}
    if (!$a.Events.Count) {return 'NoEvents'}
    $fromA=$fromB=0
    for ($i=0; $i -lt $a.Events.Count; $i++) {
        $x=$a.Events[$i]
        $y=$b.Events[$i]
        if ($x.Sender -ne $y.Sender) {return 'SenderOrOrderDifference'}
        if ($x.Frame -ne $y.Frame) {return 'FrameDifference'}
        if ($x.Sender -eq $a.Local) {$fromA++}
        elseif ($x.Sender -eq $b.Local) {$fromB++}
        else {return 'UnexpectedSender'}
    }
    if (!$fromA -or !$fromB) {return 'OneWayOnly'}
    if ($fromA -ne 1 -or $fromB -ne 1) {return 'ExtraEvents'}
    return 'BidirectionalAligned'
}

function Format-PingRound($round) {
    if (!$round) {return}
    $events=@(foreach ($event in $round.Events) { "$($event.Sender)@$($event.Frame)" })
    "local=$($round.Local) seq=$($round.Seq) events=[$($events -join ', ')] appends=$($round.Appends) otherGroups=[$($round.OtherGroups -join ', ')]"
}
$a=Read-PingRound $Left $LeftFromEnd
$b=if ($Right) { Read-PingRound $Right $RightFromEnd }
[pscustomobject]@{
    Verdict=Get-PingVerdict $a $b
    Left=Format-PingRound $a
    Right=Format-PingRound $b
    LeftEvents=$a.Events.ToArray()
    RightEvents=if ($b) { $b.Events.ToArray() }
}
