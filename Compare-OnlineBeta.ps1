# Beta2 compares the confirmed table. Beta3 verifies the fixed pre-team table.
# Preserve legacy Beta1 log comparison for the previous test package.
[CmdletBinding()]
param(
    [Parameter(Mandatory,Position=0)][string]$Left,
    [Parameter(Mandatory,Position=1)][string]$Right,
    [ValidateRange(1,9999)][int]$LeftFromEnd=1,
    [ValidateRange(1,9999)][int]$RightFromEnd=1
)
$ErrorActionPreference='Stop'

function Read-BetaRound([string]$FileName,[int]$FromEnd) {
    $history=[Collections.Generic.List[object]]::new()
    $path=(Get-Item -LiteralPath $FileName).FullName
    $reader=[IO.StreamReader]::new([IO.File]::Open($path,'Open','Read','ReadWrite,Delete'))
    $round=$null
    $version=$build=''
    try {
        while ($null -ne ($line=$reader.ReadLine())) {
            if ($line -match '^RA3 Online Adjutant v(\S+) \(([^)]+)\) loaded') {
                $round=$null
                $version=$Matches[1]
                $build=$Matches[2]
            } elseif ($line -match '^online: match-begin ') {
                if ($version -notin '2.8.0-online-beta1','2.8.0-online-beta2','2.8.0-online-beta3-preset','2.9.0-ai-timing-0.1' -or
                    $line -notmatch '^online: match-begin seq=(\d+) env=(\S+) enabled=([01]) mode=(full|selected) difficulty=([0-3]) code=(\d{3})$') {
                    $round=$null
                } else {
                    $round=[pscustomobject]@{
                        Seq=$Matches[1]; Env=$Matches[2]; Enabled=[int]$Matches[3]
                        Mode=$Matches[4]; Difficulty=[int]$Matches[5]; Code=$Matches[6]
                        Version=$version; Table=[ordered]@{}; Humans=''; View=-1
                        Committed=$false; ConfigMask=0; TeamOk=@{}; Started=@()
                        Target=-1; Health30=@{}; Stage=''; PreFrame='unknown'
                        Build=$build; Local=-1; Slots=''; State=-1
                        Data=[Collections.Generic.List[string]]::new()
                        Sent=[Collections.Generic.List[string]]::new()
                        Seen=[Collections.Generic.List[string]]::new()
                        Created=[Collections.Generic.List[string]]::new()
                        Counts=@{}; Error=''
                    }
                }
                $history.Add($round)
                if ($history.Count -gt $FromEnd) { $history.RemoveAt(0) }
            } elseif ($round -and $line -match '^online: ([\w-]+) seq=(\d+)(?: |$)') {
                if ($round.Error) { continue }
                $k=$Matches[1]
                if ($Matches[2] -ne $round.Seq) { $round.Error='mixed rounds'; continue }
                if ($k -in @('reject','create-fail','input-drop','input-timer-fail','inject-fail','event-expired',
                    'event-invalid','event-count-reset-fail','pause-timeout','born-failed','born-overflow',
                    'born-miss','settle-drop','unscoped-ai','config-invalid','config-abort') -or
                    $line -match '^online: (apply .* (failed=[1-9]|expired=1|unresolved)|transfer .* ok=0)') {
                    if (!$round.Error) { $round.Error=$line }
                }
                if ($k -eq 'setup' -and $line -match ' outcome=(\d+)') { $round.State=[int]$Matches[1] }
                $timing=$round.Version -eq '2.9.0-ai-timing-0.1'
                $preset=$timing -or $round.Version -eq '2.8.0-online-beta3-preset'
                if ($timing -and $k -eq 'timing-skip') { $round.Error=$line; continue }
                if ($timing -and $k -eq 'timing-plan') {
                    if (!$round.Committed -or $round.Target -ge 0 -or
                        $line -notmatch ' stage=(pre-team|tick) target=(\d+) preFrame=(\d+) frameValid=([01]) ') {
                        $round.Error='Invalid timing plan'; continue
                    }
                    $round.Stage=$Matches[1]; $round.Target=[int]$Matches[2]
                    if ($Matches[4] -eq '1') { $round.PreFrame=$Matches[3] }
                    if ($round.Target -gt 60 -or (($round.Stage -eq 'pre-team') -ne ($round.Target -eq 0))) {
                        $round.Error='Invalid timing stage'
                    }
                }
                $usesTable=$preset -or $round.Version -eq '2.8.0-online-beta2'
                if ($preset) {
                    if ($k -in @('preset-skip','config-wait','config-send','config-recv','config-commit')) {
                        $round.Error="unexpected preset event $k"; continue
                    }
                    if ($k -eq 'team-check') {
                        if ($line -notmatch ' frame=([0-9]+) slot=([23]) status=([a-z-]+)$') {
                            $round.Error='bad team check'; continue
                        }
                        $slot=$Matches[2]
                        $round.TeamOk[$slot]=$Matches[3] -eq 'ok'
                        $deadline=if ($timing) {30+$round.Target} else {30}
                        if ($timing -and [int]$Matches[1] -eq $deadline) { $round.Health30[$slot]=$round.TeamOk[$slot] }
                        if (!$round.TeamOk[$slot] -and [int]$Matches[1] -ge $deadline) {
                            $round.Error=$line; continue
                        }
                    }
                    if ($k -eq 'preset-commit') {
                        if ($round.Committed -or $round.ConfigMask -ne 12 -or
                            $line -notmatch ' stage=pre-team slots=\[2,3\]$' -or
                            $round.Table['2'] -ne '102' -or $round.Table['3'] -ne '113') {
                            $round.Error='wrong preset table'; continue
                        }
                        $round.Committed=$true
                    }
                }
                if ($usesTable) {
                    $stage=if ($preset) {'stage=pre-team'} else {'frame=30'}
                    if ($k -eq 'targets' -and $line -match ' local=(\d+) slots=\[([0-9,]+)\] count=(\d+)$') {
                        $round.View=[int]$Matches[1]
                        $round.Humans=$Matches[2]
                        if ([int]$Matches[3] -ne $round.Humans.Split(',').Count) { $round.Error='target count' }
                    }
                    if ($k -eq 'config-slot') {
                        if ($round.Committed -or $line -notmatch (' '+$stage+' slot=(\d+) code=([01][01][0-3])$')) {
                            $round.Error='invalid configuration row'; continue
                        }
                        $slot=$Matches[1]; $code=$Matches[2]
                        if ($round.Table.Contains($slot) -or [int]$slot -lt 2 -or [int]$slot -ge 20) {
                            $round.Error='duplicate or invalid slot'; continue
                        }
                        $round.Table[$slot]=$code
                        $round.ConfigMask=$round.ConfigMask -bor (1 -shl [int]$slot)
                    }
                    if ($k -eq 'create-start') {
                        if ($timing) {
                            if (!$round.Committed -or $round.Target -lt 0 -or
                                $line -notmatch ' stage=(pre-team|tick) slot=([23]) code=(102|113) target=(\d+) frame=(\d+) frameValid=([01])$' -or
                                $Matches[1] -ne $round.Stage -or $round.Table[$Matches[2]] -ne $Matches[3] -or
                                [int]$Matches[4] -ne $round.Target -or ($round.Target -gt 0 -and
                                ($Matches[6] -ne '1' -or [int]$Matches[5] -ne $round.Target))) {
                                $round.Error="Invalid timed creation $line"
                            } else { $round.Started+=$Matches[2] }
                        } elseif (!$round.Committed -or $line -notmatch (' '+$stage+' slot=(\d+) code=(1[01][0-3])$') -or
                            $round.Table[$Matches[1]] -ne $Matches[2]) { $round.Error='wrong creation frame or slot settings' }
                        else { $round.Started+=$Matches[1] }
                    }
                    if ($k -eq 'config-commit') {
                        if ($round.Committed -or !$round.ConfigMask -or
                            $line -notmatch ' frame=30 targets=([0-9A-F]+) offers=\1 confirmations=\1$' -or
                            [Convert]::ToInt32($Matches[1],16) -ne $round.ConfigMask) {
                            $round.Error='incomplete configuration commit'
                        } else { $round.Committed=$true }
                    }
                }
                if ($k -eq 'ready' -and $line -match ' local=(\d+) slots=\[([0-9,]*)\] count=(\d+)$') {
                    $round.Local=[int]$Matches[1]; $round.Slots=$Matches[2]
                    $total=if ($round.Slots) {$round.Slots.Split(',').Count} else {0}
                    if ([int]$Matches[3] -ne $total) { $round.Error='slot count' }
                }
                if ($k -eq 'create' -and $line -match ' slot=(\d+) .* difficulty=(\d+)$') {
                    $slot=$Matches[1]; $diff=$Matches[2]
                    $round.Created.Add($slot)
                    if ($usesTable) {
                        if (!$round.Committed -or !$round.Table.Contains($slot) -or
                            $round.Table[$slot] -notlike "1?$diff") { $round.Error='creation differs from committed table' }
                    } elseif ([int]$diff -ne $round.Difficulty) { $round.Error='difficulty' }
                }
                if ($k -eq 'inject') {
                    if ($line -match ' slot=(\d+) index=(\d+) (group=\d+ count=\d+ ids=\[.*\])$' -and
                        [int]$Matches[1] -eq $round.Local -and $Matches[1] -eq $Matches[2]) {
                        $round.Sent.Add($Matches[3])
                    } else { $round.Error='sender or inject fields' }
                    continue
                }
                if ($k -eq 'dispatch') {
                    if ($line -notmatch ' frame=(\d+) slot=(\d+) (group=8[0-3] count=\d+ ids=\[.*\])$') {
                        $round.Error='dispatch fields'
                    } elseif ($Matches[2] -notin $round.Slots.Split(',')) {
                        $round.Error='unknown sender'
                    } elseif ([int]$Matches[2] -eq $round.Local) { $round.Seen.Add($Matches[3]) }
                }
                if ($k -notin @('targets','ready','skip-nonplayer','create','route','production','dispatch',
                    'event','apply','control','ai','fill','born','born-settled','born-cancel','transfer',
                    'audit','payload','config-slot','config-commit','create-start','preset-commit','team-check')) { continue }
                $round.Counts[$k]=1+[int]$round.Counts[$k]
                $value=$line -replace ' seq=\d+','' -replace ' (player|ai|mgr|before|target|actual|team)=(?:0x)?[0-9A-Fa-f]+',''
                if ($k -in @('ready','targets')) { $value=$value -replace ' local=\d+','' }
                $round.Data.Add($value)
            }
        }
    } finally { $reader.Dispose() }
    if ($history.Count -lt $FromEnd -or !$history[0]) {throw "Expected an online beta round in $path"}
    return $history[0]
}

$a=Read-BetaRound $Left $LeftFromEnd
$b=Read-BetaRound $Right $RightFromEnd
foreach ($r in @($a,$b)) {
    if ($r.Error) {throw "Round $($r.Seq) slot $($r.Local): $($r.Error)"}
    $code='{0}{1}{2}' -f $r.Enabled,[int]($r.Mode -eq 'selected'),$r.Difficulty
    if ($r.Code -ne $code) {throw 'Invalid settings code'}
}
$usesTable=$a.Version -in '2.8.0-online-beta2','2.8.0-online-beta3-preset','2.9.0-ai-timing-0.1'
if ($a.Target -ne $b.Target -or $a.Stage -ne $b.Stage) { throw 'Different timing plans' }
if ($a.Version -ne $b.Version -or $a.Env -ne $b.Env -or $a.Build -ne $b.Build -or
    (!$usesTable -and $a.Code -ne $b.Code)) {
    throw "SettingsMismatch: $($a.Version)/$($a.Env)/$($a.Build)/$($a.Code) vs $($b.Version)/$($b.Env)/$($b.Build)/$($b.Code)"
}
if (!$usesTable -and !$a.Enabled) {
    if ($a.State -ne 2 -or $b.State -ne 2 -or $a.Data.Count -or $b.Data.Count) {throw 'Invalid disabled round'}
    return [pscustomobject]@{Verdict='DisabledBoth';Code=$a.Code}
}
foreach ($r in @($a,$b)) {
    if ($r.Version -eq '2.9.0-ai-timing-0.1' -and
        (!$r.Health30['2'] -or !$r.Health30['3'])) { throw 'Missing valid creation +30 team checks' }
    if ($r.Version -in '2.8.0-online-beta3-preset','2.9.0-ai-timing-0.1') {
        if (!$r.TeamOk['2'] -or !$r.TeamOk['3']) {throw 'Missing valid team checks'}
        if (($r.Started -join ',') -ne '2,3') { throw 'Preset start order' }
    }
    if ($usesTable) {
        $active=@($r.Table.Keys | Where-Object { $r.Table[$_] -like '1??' })
        $state=if ($r.Enabled) {6} else {2}
        if (!$r.Committed -or $r.View -ne $r.Local -or $r.Table[[string]$r.Local] -ne $r.Code -or
            ($r.Table.Keys -join ',') -ne $r.Humans -or ($active -join ',') -ne $r.Slots -or
            [int]$r.Counts['create-start'] -ne $active.Count -or $r.State -ne $state) { throw "Incomplete setup or local configuration mismatch at slot $($r.Local)" }
    } elseif ($r.State -ne 6 -or $r.Created.Count -lt 2 -or [string]$r.Local -notin $r.Created) {
        throw 'Incomplete setup or different slot order'
    }
    if ($r.Counts.ready -ne 1 -or $r.Counts.targets -ne 1 -or ($r.Created -join ',') -ne $r.Slots) {
        throw 'Incomplete setup or different slot order'
    }
    if (($r.Sent -join '|') -ne ($r.Seen -join '|')) { throw "Unmatched sends at slot $($r.Local)" }
    foreach ($k in @('payload','event','apply')) {
        if ([int]$r.Counts[$k] -ne [int]$r.Counts.dispatch) {throw "Incomplete $k records at slot $($r.Local)"}
    }
}
if ($a.Local -eq $b.Local) {throw 'Both logs are from the same slot'}
for ($i=0;$i -lt [Math]::Max($a.Data.Count,$b.Data.Count);++$i) {
    $x=if ($i -lt $a.Data.Count) {$a.Data[$i]} else {'<end>'}
    $y=if ($i -lt $b.Data.Count) {$b.Data[$i]} else {'<end>'}
    if ($x -eq '<end>' -or $y -eq '<end>') {throw "Unequal log tails after $i shared records A=[$x] B=[$y]"}
    if ($x -cne $y) {throw "First difference #$($i+1) A=[$x] B=[$y]"}
}
[pscustomobject]@{
    Verdict=if (!$a.Slots) {'DisabledBoth'} elseif (!$a.Counts.dispatch) {'NoEvents'} elseif (!$a.Sent.Count -or !$b.Sent.Count) {'OneWayMatched'} else {'BothDirectionsMatched'}
    Version=$a.Version; Slots=$a.Slots; LocalCodes="$($a.Code),$($b.Code)"
    CreationStage=$a.Stage; TargetFrame=$a.Target; PreTeamFrames="$($a.PreFrame),$($b.PreFrame)"
    SlotCodes=if ($usesTable) {($a.Table.Keys | ForEach-Object {"$_=$($a.Table[$_])"}) -join ','} else {$a.Code}
    Code=$a.Code; Mode=$a.Mode; Difficulty=$a.Difficulty
    LocalSlots="$($a.Local),$($b.Local)"; Sent="$($a.Sent.Count),$($b.Sent.Count)"
    Events=[int]$a.Counts.dispatch; Transfers=[int]$a.Counts.transfer
    Births=[int]$a.Counts.born; Settled=[int]$a.Counts['born-settled']
    AuditLines=[int]$a.Counts.audit; Compared=$a.Data.Count
}
