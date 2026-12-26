param(
    [Parameter(Mandatory = $true)][string]$Left,
    [Parameter(Mandatory = $true)][string]$Right,
    [int]$Seq = 0,
    [switch]$SkipAi,
    [switch]$IgnoreSeq
)

$ErrorActionPreference = "Stop"
$categories = @(
    "targets", "ready", "skip-nonplayer", "create", "dispatch", "event", "apply", "control",
    "ai", "fill", "born", "born-settled", "born-cancel", "settle-drop",
    "born-failed", "born-overflow", "transfer"
)
if ($SkipAi) {
    $categories = $categories | Where-Object { $_ -notin @("ai", "fill") }
}

function Read-OnlineLog([string]$path) {
    $map = @{}
    foreach ($c in $categories) {
        $map[$c] = New-Object System.Collections.Generic.List[string]
    }
    foreach ($line in Get-Content -LiteralPath $path) {
        if ($line -notmatch '^online: ([A-Za-z0-9-]+)') { continue }
        $category = $Matches[1]
        if (!$map.ContainsKey($category)) { continue }
        if ($Seq -gt 0 -and $line -notmatch " seq=$Seq ") { continue }
        $normalized = $line.Substring($line.IndexOf(": ") + 2)
        if ($IgnoreSeq) {
            $normalized = $normalized -replace ' seq=[0-9]+', ''
        }
        $normalized = $normalized -replace ' (player|ai|mgr)=(?:0x)?[0-9A-Fa-f]+', ''
        $normalized = $normalized -replace ' (before|target|actual)=(?:0x)?[0-9A-Fa-f]+', ''
        $normalized = $normalized -replace ' team=(?:0x)?[0-9A-Fa-f]+', ''
        if ($category -in @("targets", "ready")) {
            $normalized = $normalized -replace ' local=[0-9]+', ''
        }
        $map[$category].Add($normalized)
    }
    return $map
}

$leftMap = Read-OnlineLog $Left
$rightMap = Read-OnlineLog $Right
$failed = 0
foreach ($category in $categories) {
    $a = $leftMap[$category]
    $b = $rightMap[$category]
    if ($a.Count -ne $b.Count) {
        Write-Host ("FAIL {0}: left={1} right={2}" -f $category, $a.Count, $b.Count)
        $failed++
        continue
    }
    $firstDifference = -1
    for ($i = 0; $i -lt $a.Count; $i++) {
        if ($a[$i] -ne $b[$i]) {
            $firstDifference = $i
            break
        }
    }
    if ($firstDifference -lt 0) {
        Write-Host ("PASS {0}: {1} lines" -f $category, $a.Count)
        continue
    }
    Write-Host ("FAIL {0}: first difference at line {1}" -f $category, ($firstDifference + 1))
    Write-Host ("  left : {0}" -f $a[$firstDifference])
    Write-Host ("  right: {0}" -f $b[$firstDifference])
    $failed++
}

if ($failed -gt 0) {
    Write-Host ("{0} categories differ" -f $failed)
    exit 2
}
Write-Host "online alpha logs match"
exit 0
