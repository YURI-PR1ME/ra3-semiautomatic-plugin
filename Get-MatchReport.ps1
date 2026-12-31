# Read only the plugin's own status lines. A loaded client does not tell us
# whether the player opened a skirmish, a replay, or an online room.
param([string]$LogPath = (Join-Path $PSScriptRoot 'dist\adjutant.log'))
$ErrorActionPreference = 'Stop'
$file = Get-Item -LiteralPath $LogPath
$stream = [IO.File]::Open($file.FullName,[IO.FileMode]::Open,[IO.FileAccess]::Read,
    [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
$reader = [IO.StreamReader]::new($stream)
$run = $null
$match = $null
$outcomes = @('idle','starting','disabled','existing','unavailable','failed','ready','isolation-failed')
try {
    while ($null -ne ($line = $reader.ReadLine())) {
        if ($line -match '^RA3 Online Adjutant ') {
            if ($match) { $match; $match=$null }
            $run=$null
            continue
        }
        if ($line -match '^RA3 Adjutant v(\S+) \(([^)]+)\) loaded') {
            if ($match) { $match; $match=$null }
            $run = @{Version=$Matches[1];Build=$Matches[2];GameId=$null;Menu='unreported'}
        } elseif (!$run) { continue }
        elseif ($line -match '^control: online, version=\d+ pid=(\d+)') {
            $run.GameId=[int]$Matches[1]
        } elseif ($line -match '^compat: phase=menu reason=(\S+)') {
            $run.Menu=$Matches[1]
        } elseif ($line -match '^compat: phase=match seq=(\d+) env=(\S+)') {
            if ($match) { $match }
            $match=[PSCustomObject][ordered]@{
                Version=$run.Version; GameId=$run.GameId; Build=$run.Build; Mod=$Matches[2]
                Match=[int]$Matches[1]; LocalSlot=$null; Menu=$run.Menu; Client='unknown'; PlayerRoute='unknown'; AiRoute='unknown'; Outcome='pending'
                Reason='unreported'; Production='unknown'; Mode='unknown'; Ended=$false
                PlayerSamples=0; AiSamples=0; AiProductionSamples=0; Rejections=0
                Recalls=0; BornForPlayer=0; BornForAi=0; TacticSamples=0
            }
        } elseif (!$match) { continue }
        elseif ($line -match '^compat: phase=match seq=(\d+) (.*)$') {
            if ([int]$Matches[1] -ne $match.Match) { continue }
            $details=$Matches[2]
            if ($details -match '\bsolo-slot=(\d+)') { $match.LocalSlot=[int]$Matches[1] }
            if ($details -match '\bclient=([\w.-]+)') { $match.Client=$Matches[1] }
            if ($details -match '\bplayer-route=([\w-]+)') { $match.PlayerRoute=$Matches[1] }
            if ($details -match '\bai-route=([\w-]+)') { $match.AiRoute=$Matches[1] }
            if ($details -match '\breason=([\w-]+)') { $match.Reason=$Matches[1] }
            if ($details -match '\bproduction=([01])\b') {
                $match.Production=if ($Matches[1] -eq '1') {'verified'} else {'incompatible'}
            }
        } elseif ($line -match '^orders: ready match=(\d+) .*selectedOnly=([01])\b') {
            if ([int]$Matches[1] -eq $match.Match) {
                $match.Mode=if ($Matches[2] -eq '1') {'selected'} else {'full'}
            }
        } elseif ($line -match '^setup: sequence=(\d+) outcome=(\d+)\b') {
            if ([int]$Matches[1] -ne $match.Match) { continue }
            $code=[int]$Matches[2]
            $match.Outcome=if ($code -lt $outcomes.Count) { $outcomes[$code] } else { "outcome-$code" }
            if ($match.Outcome -eq 'ready') {
                if ($match.Reason -eq 'production') { $match.Outcome='units-only' }
                elseif ($match.Reason -eq 'unreported') { $match.Reason='ok' }
            }
        } elseif ($line -match '^handoff: match ended') { $match.Ended=$true }
        elseif ($match.Ended -or $match.Outcome -notin @('ready','units-only')) { continue }
        elseif ($line -match '^orders: source=(ai|player) msg=\w+ ids=\[\d+') {
            if ($Matches[1] -eq 'ai') { $match.AiSamples++ } else { $match.PlayerSamples++ }
        } elseif ($line -match '^orders: rejected ') { $match.Rejections++ }
        elseif ($line -match '^production: allow ') { $match.AiProductionSamples++ }
        elseif ($line -match '^handoff: recall selected=\d+ moved=(\d+)') {
            $match.Recalls += [int]$Matches[1]
        } elseif ($line -match '^handoff: born (player|ai) unit=') {
            if ($Matches[1] -eq 'ai') { $match.BornForAi++ } else { $match.BornForPlayer++ }
        } elseif ($line -match '^tactics: delivered .+ filled=[1-9]') { $match.TacticSamples++ }
    }
    if ($match) { $match }
} finally {
    $reader.Dispose()
    $stream.Dispose()
}
