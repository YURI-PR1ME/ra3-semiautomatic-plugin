# Read historical text logs only. No running game or administrator rights needed.
[CmdletBinding()]
param(
    [string]$CoronaLogs = (Join-Path $env:APPDATA 'CoronaLauncher\CoronaData\Logs'),
    [string]$Projects = (Split-Path -Parent $PSScriptRoot),
    [string[]]$ExtraLog = @()
)
$ErrorActionPreference = 'Stop'
$culture = [Globalization.CultureInfo]::InvariantCulture

function Read-SharedLog([System.IO.FileInfo]$File) {
    # A running client can keep the writer open between games.
    $share = [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
    $stream = [IO.File]::Open($File.FullName, 'Open', 'Read', $share)
    try {
        $reader = [IO.StreamReader]::new($stream)
        try { $reader.ReadToEnd() -split '\r?\n' } finally { $reader.Dispose() }
    } finally { $stream.Dispose() }
}

function Read-CoronaRuns([System.IO.FileInfo]$File) {
    if ($File.BaseName -notmatch '^CoronaLauncher-Log-([\d.]+)-(\d{4}-\d\d-\d\d-\d\d\.\d\d\.\d\d)$') { return }
    $client = $Matches[1]
    $origin = [datetime]::ParseExact($Matches[2], 'yyyy-MM-dd-HH.mm.ss', $culture)
    $active = @{}
    $number = 0
    foreach ($line in (Read-SharedLog $File)) {
        $number++
        if ($line -notmatch '^(\d\d:\d\d:\d\d\.\d{3})\|') { continue }
        $at = $origin.Add([timespan]::Parse($Matches[1], $culture))
        if ($line -match 'IPC - (\d+) - Process full path: .*\\RA3_1\.12\.game(?:\s|$)') {
            $id = $Matches[1]
            $active[$id] = [pscustomobject]@{
                Client=$client; GamePid=$id; Mod=''; Start=$at; Last=$at; Exit=$null
                SelectionRules=$false; MultiSelect=$false; AccessViolation=$false
                Source=$File.Name; Line=$number
            }
            continue
        }
        if ($line -match 'Game process exited, process ID: (\d+)\b') {
            $id = $Matches[1]
            if ($active.ContainsKey($id)) {
                $run = $active[$id]
                $run.Exit = $run.Last = $at
                if ($run.Mod) { $run }
                $active.Remove($id)
            }
            continue
        }
        if ($line -match 'IPC - (\d+) - (.+)$') {
            $run = $active[$Matches[1]]
            $eventText = $Matches[2]
            if (!$run) { continue }
            $run.Last = $at
            if ($eventText -match 'CompleteInitialization ending when .*\\corona_([\d.]+)\.skudef\b') {
                $run.Mod = $Matches[1]
            } elseif ($eventText -match 'Enabling custom selection rules') {
                $run.SelectionRules = $true
            } elseif ($eventText -match 'same type unit multi selection command set') {
                $run.MultiSelect = $true
            }
        } elseif ($active.Count -eq 1 -and $line -match '\[RA3DEBUG\].*EXCEPTION_ACCESS_VIOLATION') {
            # This event lacks a PID. Never assign it when games overlap.
            $run = @($active.Values)[0]
            $run.AccessViolation = $true
            $run.Last = $at
        }
    }
    foreach ($run in $active.Values) {
        if (!$run.Mod) { continue }
        # There may be no more IPC output until the game exits. The last
        # observation in the file is a lower bound, not the end of the run.
        # Keep these matches explicitly provisional, even for today's log.
        if ($run.Start.Date -eq [datetime]::Today -and $run.Last -lt (Get-Date)) {
            $run.Last=Get-Date
        }
        $run
    }
}

function Read-AdjutantRuns([System.IO.FileInfo]$File) {
    $current = $null
    $number = 0
    foreach ($line in (Read-SharedLog $File)) {
        $number++
        if ($line -match '^RA3 Adjutant v') { $current = $null }
        if ($line -match '^control: online, version=(\d+) pid=(\d+)\b') {
            $current = [pscustomobject]@{
                Project=$(if ($File.Directory.Name -eq 'dist') { $File.Directory.Parent.Name } else { $File.Directory.Name })
                Protocol=$Matches[1]; GamePid=$Matches[2]; Reasons=@(); Dispatcher=''
                PlayerGroups=0; AiGroups=0; Moves=0; Handoffs=0; ProductionAllowed=0
                Line=$number; FirstSelection=$null; Created=0; IsolationFailures=0
                OwnSelection=$false; OrdersReady=$false; Outcomes=@()
            }
            $current
        } elseif ($current) {
            if ($line -match '^selection: (\d\d:\d\d:\d\d\.\d{3}) ') {
                if ($null -eq $current.FirstSelection) {
                    $current.FirstSelection = [timespan]::Parse($Matches[1], $culture)
                }
                if ($line -match '\bown=[1-9]\d*\b') { $current.OwnSelection = $true }
            } elseif ($line -match '^compat: phase=menu dispatcher=([a-z0-9_-]+)') {
                $current.Dispatcher=$Matches[1]
            } elseif ($line -match '^compat: .*?reason=([a-z0-9_-]+)') {
                $current.Reasons += $Matches[1]
            } elseif ($line -match '^setup: sequence=(\d+) outcome=(\d+)\b') {
                $current.Outcomes += "$($Matches[1])=$($Matches[2])"
                if ($Matches[2] -eq '7') { $current.IsolationFailures++ }
            } elseif ($line -match '^setup: createAI ') {
                $current.Created++
            } elseif ($line -match '^orders: ready ') {
                $current.OrdersReady = $true
            } elseif ($line -match '^orders: source=(player|ai) msg=([0-9A-F]+) ids=\[[1-9]') {
                if ($Matches[1] -eq 'player') { $current.PlayerGroups++ } else { $current.AiGroups++ }
                if ($Matches[2] -eq '214') { $current.Moves++ }
            } elseif ($line -match '^handoff: (take|give) .*changed=[1-9]') {
                $current.Handoffs++
            } elseif ($line -match '^production: allow ') {
                $current.ProductionAllowed++
            }
        }
    }
}

function Test-RunOverlap($Run, $Session) {
    # Old adjutant logs record only HH:mm:ss. Include midnight rollovers and
    # the launcher filename's one-second precision. A PID alone is insufficient.
    if ($null -eq $Session.FirstSelection) { return $false }
    $first = $Run.Start.AddSeconds(-1)
    $observed = $first.Date.Add($Session.FirstSelection)
    if ($observed -lt $first) { $observed = $observed.AddDays(1) }
    return $observed -le $Run.Last.AddSeconds(1)
}

$runs = @(Get-ChildItem -LiteralPath $CoronaLogs -File -Filter 'CoronaLauncher-Log-*.txt' |
    Sort-Object Name | ForEach-Object { Read-CoronaRuns $_ })
$logs = @(Get-ChildItem -LiteralPath $Projects -Directory -Filter 'RA3-Adjutant-*' |
    ForEach-Object {
        $log = Join-Path $_.FullName 'dist\adjutant.log'
        if (Test-Path -LiteralPath $log -PathType Leaf) { Get-Item -LiteralPath $log }
    })
foreach ($path in $ExtraLog) {
    if (Test-Path -LiteralPath $path -PathType Leaf) { $logs += Get-Item -LiteralPath $path }
    else { Write-Warning "No additional log at $path" }
}
$sessions = @($logs | Sort-Object FullName -Unique | ForEach-Object { Read-AdjutantRuns $_ })
foreach ($run in $runs) {
    $samePid = @($sessions | Where-Object { $_.GamePid -eq $run.GamePid })
    $candidates = @($samePid | Where-Object { Test-RunOverlap $run $_ })
    $match = $null
    $status = if ($samePid.Count) { 'Unconfirmed' } else { 'NoEvidence' }
    if ($candidates.Count -gt 0) {
        $status = 'Ambiguous'
        if ($candidates.Count -eq 1) {
            $candidate = $candidates[0]
            $possible = @($runs | Where-Object {
                $_.GamePid -eq $candidate.GamePid -and (Test-RunOverlap $_ $candidate)
            })
            if ($possible.Count -eq 1) {
                $match = $candidate
                $status = if ($null -eq $run.Exit) { 'Provisional' } else { 'Matched' }
            }
        }
    }
    [pscustomobject]@{
        Start=$run.Start.ToString('yyyy-MM-dd HH:mm:ss'); Client=$run.Client
        Mod=$run.Mod; GamePid=$run.GamePid; Correlation=$status; Project=$match.Project
        Outcomes=($match.Outcomes -join ','); Created=$match.Created
        IsolationFailures=$match.IsolationFailures; OwnSelection=$match.OwnSelection
        OrdersReady=$match.OrdersReady; CustomSelection=$run.SelectionRules
        MultiSelect=$run.MultiSelect; AccessViolation=$run.AccessViolation
        ExitLogged=($null -ne $run.Exit); CoronaLog=$run.Source; CoronaLine=$run.Line
        AdjutantLine=$match.Line; Dispatcher=$match.Dispatcher; Reasons=($match.Reasons -join ',')
        PlayerGroups=$match.PlayerGroups; AiGroups=$match.AiGroups; MoveSamples=$match.Moves
        Handoffs=$match.Handoffs; ProductionAllowed=$match.ProductionAllowed
    }
}
