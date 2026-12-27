# Compare corresponding runs in two logs. Match the order of recorded games,
# never the machine-local sequence numbers. No result implies gameplay success.
[CmdletBinding()]
param(
    [Parameter(Mandatory,Position=0)][string]$Left,
    [Parameter(Mandatory,Position=1)][string]$Right,
    [ValidateRange(0,9999)][int]$Last=0
)
$ErrorActionPreference='Stop'
function Get-TimingRounds([string]$FileName) {
    $round=$null
    $ours=$false
    foreach ($line in [IO.File]::ReadLines((Get-Item -LiteralPath $FileName).FullName)) {
        if ($line -match '^RA3 Online Adjutant v(\S+) ') {
            $ours=$Matches[1] -eq '2.9.0-ai-timing-0.1'
            $round=$null
        } elseif ($line -match '^online: match-begin ') {
            if (!$ours) { throw "Use a dedicated timing log in $FileName" }
            $round=[pscustomobject]@{Target='-'; PreFrame='?'; FirstTick='?'; Fault=''; FirstOK=@{}; Names=@{}}
            $round
        } elseif ($round) {
            if ($line -match '^online: timing-plan .* stage=(\S+) target=(\d+) preFrame=(\d+) frameValid=(\d+)') {
                $round.Target=if ($Matches[1] -eq 'pre-team') {'pre-team'} else {"F$($Matches[2])"}
                if ($Matches[4] -eq '1') { $round.PreFrame=$Matches[3] }
            } elseif ($line -match '^online: timing-first-tick .* frame=(\d+)') {
                $round.FirstTick=$Matches[1]
            } elseif ($line -match '^online: timing-player .* stage=pre-team .* slot=([23]) .* nameMatch=(\S+) prefixBytes=(-?\d+)') {
                $round.Names[$Matches[1]]="$($Matches[2])/$($Matches[3])"
            } elseif ($line -match '^online: team-check .* frame=(\d+) slot=(\d+) status=(\S+)') {
                if ($Matches[3] -eq 'ok') {
                    if (!$round.FirstOK.ContainsKey($Matches[2])) { $round.FirstOK[$Matches[2]]=$Matches[1] }
                } elseif (!$round.Fault) {
                    $round.Fault="F$($Matches[1])/S$($Matches[2])/$($Matches[3])"
                }
            } elseif ($line -match '^online: (timing-skip|preset-skip|create-fail|reject) ') {
                $round.Fault=$line
            }
        }
    }
}
$a=@(Get-TimingRounds $Left)
$b=@(Get-TimingRounds $Right)
if (!$Last -and $a.Count -ne $b.Count) { throw "Different round counts. Use -Last N only after confirming alignment." }
if (!$Last) { $Last=$a.Count }
if (!$Last -or $Last -gt [Math]::Min($a.Count,$b.Count)) { throw 'Insufficient timing rounds' }
for ($n=$Last;$n -gt 0;$n--) {
    $x=$a[-$n]; $y=$b[-$n]
    $outcome=''; $info=''
    try {
        $result=& (Join-Path $PSScriptRoot 'Compare-OnlineBeta.ps1') $Left $Right -LeftFromEnd $n -RightFromEnd $n
        $outcome=$result.Verdict
        $info="events=$($result.Events) transfers=$($result.Transfers) births=$($result.Births)"
    } catch { $outcome='Review'; $info=$_.Exception.Message }
    [pscustomobject]@{
        Run=$Last-$n+1; Targets="$($x.Target)/$($y.Target)"
        PreFrames="$($x.PreFrame)/$($y.PreFrame)"; FirstTicks="$($x.FirstTick)/$($y.FirstTick)"
        TeamsA="2=$($x.FirstOK['2']) 3=$($x.FirstOK['3'])"
        TeamsB="2=$($y.FirstOK['2']) 3=$($y.FirstOK['3'])"
        PreNamesA="2=$($x.Names['2']) 3=$($x.Names['3'])"
        PreNamesB="2=$($y.Names['2']) 3=$($y.Names['3'])"
        FirstIssueA=$x.Fault; FirstIssueB=$y.Fault; Comparison=$outcome; Detail=$info
    }
}
