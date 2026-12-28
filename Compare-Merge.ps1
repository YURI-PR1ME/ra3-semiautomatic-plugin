[CmdletBinding()]
param(
    [Parameter(Mandatory,Position=0)][string]$Left,
    [Parameter(Mandatory,Position=1)][string]$Right,
    [ValidateRange(1,9999)][int]$FromEnd=1
)
$ErrorActionPreference='Stop'
function Read-MergeRound([string]$FileName) {
    $reader=[IO.StreamReader]::new([IO.File]::Open((Get-Item -LiteralPath $FileName).FullName,'Open','Read','ReadWrite,Delete'))
    $history=[Collections.Generic.List[object]]::new()
    $current=$null
    $build=''
    try {
        while ($null -ne ($line=$reader.ReadLine())) {
            if ($line -match '^RA3 Online Adjutant v(\S+) \(([^)]+)\) loaded') {
                if ($Matches[1] -ne '2.9.0-online-merge1.1') { throw 'Use the merge1.1 adjutant.log only' }
                $build=$Matches[2]; $current=$null
            }
            if ($line -match '^online: merge-begin seq=(\d+) env=(\S+)') {
                $current=[pscustomobject]@{
                    Seq=$Matches[1]; Env=$Matches[2]; Build=$build; Local=''; Code=''; Tag=''
                    Target=''; Slots=[ordered]@{}; Ids=[ordered]@{}; Started=@(); Created=@()
                    Teams=@{}; Audit=@{}; Events=@(); Applied=@(); Births=@()
                    Ready=$false; Issue=''; Stage=''; Mask=0; Enabled=0
                }
                $history.Add($current)
                if ($history.Count -gt $FromEnd) { $history.RemoveAt(0) }
            }
            if (!$current -or $line -notmatch '^online: ([\w-]+) seq=(\d+)(.*)$') {continue}
            $kind=$Matches[1];$seq=$Matches[2];$v=$Matches[3]
            if ($seq -ne $current.Seq) {throw 'Mixed sessions'}
            if ($kind -in 'merge-skip','reject','create-fail','event-expired','input-drop','event-invalid','born-failed','born-overflow','inject-fail','pause-timeout' -or
                ($kind -eq 'apply' -and $v -match 'failed=[1-9]|expired=1|unresolved')) {
                if (!$current.Issue) {$current.Issue=$line}
            }
            switch ($kind) {
                'match-begin' { if ($v -match ' code=(\d{3})$') {$current.Code=$Matches[1]} }
                'targets' { if ($v -match ' local=(\d+) slots=\[([\d,]+)\]') {$current.Local=$Matches[1]; $current.Target=$Matches[2]} }
                'merge-commit' {
                    if ($v -match ' stage=pre-team frame=(\d+) frameValid=1 tag=([\w-]+) .* mask=(\w+) enabled=(\w+)$') {
                        $current.Stage=$Matches[1]; $current.Tag=$Matches[2]
                        $current.Mask=[Convert]::ToInt32($Matches[3],16)
                        $current.Enabled=[Convert]::ToInt32($Matches[4],16)
                    }
                }
                'config-slot' {
                    if ($v -match ' stage=pre-team slot=(\d+) code=([01][01][0-3])$') {
                        $current.Slots.Add($Matches[1],$Matches[2])
                    }
                }
                'merge-slot' {
                    if ($v -match ' slot=(\d+) version=(\d+) identity=([\w-]+)$') {
                        $current.Ids.Add($Matches[1],"$($Matches[3])/v$($Matches[2])")
                    }
                }
                'merge-create' {
                    if ($v -match ' slot=(\d+) frame=0 frameValid=1$') { $current.Started+=$Matches[1] }
                    else { $current.Issue=$line }
                }
                'create' {if ($v -match ' slot=(\d+) .* difficulty=(\d+)$') {
                    $current.Created+=$Matches[1]
                    if ($current.Slots[$Matches[1]] -notlike "1?$($Matches[2])") { $current.Issue=$line }
                }}
                'team-check' {if ($v -match ' frame=(\d+) slot=(\d+) status=(\S+)') {
                    $current.Teams[$Matches[2]]=$Matches[3]
                    if ([int]$Matches[1] -ge 30 -and $Matches[3] -ne 'ok') {$current.Issue=$line}
                }}
                'ready' {$current.Ready=$true}
                'dispatch' {$current.Events+=$v}
                'apply' {$current.Applied+=$v}
                'audit' { if ($v -match ' frame=(\d+) slot=(\d+) ') { $current.Audit["$($Matches[1])/$($Matches[2])"]=$v } }
                'born' { $current.Births+=($v -replace ' team=[0-9A-Fa-f]+','') }
            }
        }
    } finally { $reader.Dispose() }
    if ($history.Count -lt $FromEnd) {throw "No corresponding merge round in $FileName"}
    return $history[0]
}
$a=Read-MergeRound $Left
$b=Read-MergeRound $Right
foreach ($r in @($a,$b)) {
    if ($r.Issue) {throw "Review round $($r.Seq) $($r.Issue)"}
    if (!$r.Tag -or $r.Stage -ne '0' -or !$r.Ready -or !$r.Build -or
        $r.Slots.Count -lt 2 -or $r.Slots[$r.Local] -ne $r.Code -or
        ($r.Slots.Keys -join ',') -ne $r.Target -or ($r.Ids.Keys -join ',') -ne $r.Target) {
        throw "Missing or inconsistent pre-team table in round $($r.Seq)"
    }
    $active=@($r.Slots.Keys | Where-Object {$r.Slots[$_] -like '1??'})
    $mask=0;$enabled=0
    foreach ($idx in $r.Slots.Keys) { $mask=$mask -bor (1 -shl [int]$idx) }
    foreach ($idx in $active) {
        $enabled=$enabled -bor (1 -shl [int]$idx)
        if ($r.Teams[$idx] -ne 'ok') {throw "Team not ready at slot $idx"}
    }
    if (($r.Started -join ',') -ne ($active -join ',') -or ($r.Created -join ',') -ne ($active -join ',') -or
        $r.Mask -ne $mask -or $r.Enabled -ne $enabled) {throw 'Creation differs from configured slots'}
    if ($r.Applied.Count -ne $r.Events.Count) {throw 'Incomplete event application'}
}
if ($a.Env -ne $b.Env -or $a.Build -ne $b.Build -or $a.Local -eq $b.Local -or
    $a.Target -ne $b.Target -or $a.Tag -cne $b.Tag) { throw 'Different rooms, builds, rosters or identical local slot' }
foreach ($idx in $a.Slots.Keys) {
    if ($a.Slots[$idx] -ne $b.Slots[$idx] -or $a.Ids[$idx] -cne $b.Ids[$idx]) {throw "Different player or code at slot $idx"}
}
foreach ($key in 'Events','Applied','Births') {
    if (($a.$key -join '|') -cne ($b.$key -join '|')) {throw "Different $key records or unequal log tails"}
}
$shared=0
foreach ($k in $a.Audit.Keys) {
    if ($b.Audit.ContainsKey($k)) {
        if ($a.Audit[$k] -ne $b.Audit[$k]) { throw "Audit mismatch $k" }
        ++$shared
    }
}
[pscustomobject]@{
    Verdict='MatchedObservedRecords'; Tag=$a.Tag; Locals="$($a.Local),$($b.Local)"
    Slots=($a.Slots.Keys | ForEach-Object {"$_=$($a.Slots[$_])"}) -join ','
    Created=$a.Created -join ','; Events=$a.Events.Count; Births=$a.Births.Count
    SharedAudits=$shared; ExtraAudits=$a.Audit.Count+$b.Audit.Count-2*$shared
}
