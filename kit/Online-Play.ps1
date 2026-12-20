# Online play over Tailscale for Blue Archive Mario 64 Co-op on the Xbox 360 (started by Online-Play.bat).
# Checks Tailscale and the firewall rule, remembers your answers in online-settings.txt, and runs the relay
# (udp-relay.ps1) that passes the game's traffic between your console and the other player's PC.
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$settingsFile = Join-Path $here 'online-settings.txt'
$ruleName = 'sm64coopdx relay'

function Say([string]$t, [string]$c = 'Gray') { Write-Host $t -ForegroundColor $c }
function Pause-Exit([int]$code) { Say ''; Read-Host 'Press Enter to close' | Out-Null; exit $code }

Say '=================================================' Cyan
Say ' Blue Archive Mario 64 Co-op 360 - online play (Tailscale)' Cyan
Say '=================================================' Cyan

# 1. Tailscale
$tsExe = @("$env:ProgramFiles\Tailscale\tailscale.exe", "${env:ProgramFiles(x86)}\Tailscale\tailscale.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $tsExe) {
    Say 'Tailscale is not installed. Install it from tailscale.com/download, sign in, then start this again.' Red
    Say '(The download page opens now.)'
    Start-Process 'https://tailscale.com/download/windows'
    Pause-Exit 1
}
$status = $null
try { $status = & $tsExe status --json 2>$null | ConvertFrom-Json } catch { }
$myTs = if ($status -and $status.Self) { @($status.Self.TailscaleIPs | Where-Object { $_ -like '100.*' })[0] } else { $null }
if (-not $myTs -or $status.BackendState -ne 'Running') {
    Say 'Tailscale is installed but not connected. Open Tailscale from the taskbar, sign in / Connect, then start this again.' Red
    Pause-Exit 1
}
Say "Tailscale: connected, this PC is $myTs"

# 2. Firewall rule (once): UDP 7777 in, only from the home network and Tailscale
$rule = netsh advfirewall firewall show rule name="$ruleName" 2>$null | Select-String $ruleName
if (-not $rule) {
    Say ''
    Say 'One-time setup: Windows needs a firewall rule so the game traffic can come in' Yellow
    Say '(UDP port 7777, only from your home network and from Tailscale). Windows will ask for permission.' Yellow
    Read-Host 'Press Enter to continue' | Out-Null
    $cmd = "New-NetFirewallRule -DisplayName '$ruleName' -Direction Inbound -Protocol UDP -LocalPort 7777 -RemoteAddress LocalSubnet,100.64.0.0/10 -Action Allow"
    try { Start-Process powershell -Verb RunAs -Wait -ArgumentList "-NoProfile -Command `"$cmd`"" } catch { }
    $rule = netsh advfirewall firewall show rule name="$ruleName" 2>$null | Select-String $ruleName
    if (-not $rule) { Say 'The firewall rule was not added (permission refused?). Start this again to retry.' Red; Pause-Exit 1 }
    Say 'Firewall rule added.' Green
}

# 3. Settings from last time
$set = @{}
if (Test-Path $settingsFile) {
    foreach ($l in Get-Content $settingsFile) { if ($l -match '^(\w+)=(.*)$') { $set[$Matches[1]] = $Matches[2] } }
}
function Save-Settings { $set.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" } | Set-Content -Encoding ASCII $settingsFile }

Say ''
Say 'What are you doing today?'
Say '  1  My 360 HOSTS the game'
Say '  2  My 360 JOINS someone'
Say '  3  My PC (Windows sm64coopdx v1.4) hosts or joins: nothing to run here'
$last = $set['role']
$role = Read-Host ("Choose 1, 2 or 3" + $(if ($last) { " (Enter = $last, like last time)" } else { '' }))
if (-not $role) { $role = $last }
if ($role -notin '1', '2', '3') { Say 'Please choose 1, 2 or 3.' Red; Pause-Exit 1 }
$set['role'] = $role; Save-Settings

if ($role -eq '3') {
    Say ''
    Say 'PC players need no relay: the PC is on Tailscale itself.' Green
    Say "  Joining a game: sm64coopdx -> Join -> Direct connection -> the host's Tailscale address, port 7777."
    Say "  Hosting a game: sm64coopdx -> Host (port 7777), and give the others this PC's address: $myTs"
    Say '  (The firewall rule above already lets them in.)'
    try { Set-Clipboard $myTs; Say "  ($myTs is copied, ready to paste.)" } catch { }
    Pause-Exit 0
}

if ($role -eq '1') {
    # HOST: the console's address on the home network, remembered
    $console = $set['console']
    $ask = Read-Host ("Your 360's IP address on your home network (Aurora shows it)" + $(if ($console) { " (Enter = $console)" } else { '' }))
    if ($ask) { $console = $ask.Trim() }
    if (-not ($console -as [ipaddress])) { Say 'That is not an IP address (like 192.168.1.20).' Red; Pause-Exit 1 }
    $set['console'] = $console; Save-Settings
    Say ''
    Say "Give the other player this address: $myTs" Green
    try { Set-Clipboard $myTs; Say '(It is copied, ready to paste into a message.)' Green } catch { }
    Say 'The first time, also share this PC with them in Tailscale (see Online-Play.txt, "Once").' DarkGray
    Say 'On your 360: start the game and choose Host. Keep this window open while you play.' Green
    Say ''
    & (Join-Path $here 'udp-relay.ps1') -Listen $myTs -Target $console
} else {
    # JOIN: pick the host's PC from Tailscale's online machines, remembered
    $peers = @()
    if ($status.Peer) {
        foreach ($p in $status.Peer.PSObject.Properties.Value) {
            if ($p.Online) { $peers += [pscustomobject]@{ Name = $p.HostName; Ip = @($p.TailscaleIPs | Where-Object { $_ -like '100.*' })[0] } }
        }
    }
    $hostTs = $set['host']
    Say ''
    if ($peers.Count -gt 0) {
        Say "Online in Tailscale:"
        for ($i = 0; $i -lt $peers.Count; $i++) { Say ("  {0}  {1}  ({2})" -f ($i + 1), $peers[$i].Ip, $peers[$i].Name) }
    } else {
        Say 'No other machine is online in your Tailscale. Has the host shared their PC with you, and accepted? (Online-Play.txt)' Yellow
    }
    $ask = Read-Host ("The host's number from the list, or their address (100.x.x.x)" + $(if ($hostTs) { " (Enter = $hostTs)" } else { '' }))
    if ($ask -match '^\d+$' -and [int]$ask -ge 1 -and [int]$ask -le $peers.Count) { $hostTs = $peers[[int]$ask - 1].Ip }
    elseif ($ask) { $hostTs = $ask.Trim() }
    if (-not ($hostTs -as [ipaddress])) { Say 'No host address.' Red; Pause-Exit 1 }
    $set['host'] = $hostTs; Save-Settings
    $route = Get-NetRoute -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | Sort-Object RouteMetric | Select-Object -First 1
    $lan = (Get-NetIPAddress -AddressFamily IPv4 | Where-Object { $route -and $_.InterfaceIndex -eq $route.InterfaceIndex } | Select-Object -First 1).IPAddress
    # a 360 plugged straight into this PC (Internet Connection Sharing) reaches it at 192.168.137.1
    $ics = (Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.IPAddress -eq '192.168.137.1' } | Select-Object -First 1).IPAddress
    Say ''
    Say "On your 360: once the host is in the game, start the game, choose Join, and join THIS PC: $lan" Green
    if ($ics) { Say "  (if your 360 is plugged straight into this PC with a cable, use $ics instead)" Green }
    Say '(If you answered I in Setup.bat, that address is already filled in on the Join screen.)' DarkGray
    Say 'Keep this window open while you play.' Green
    Say ''
    # listen on all of this PC's addresses; the firewall rule only lets in the home network and Tailscale
    & (Join-Path $here 'udp-relay.ps1') -Listen 0.0.0.0 -Target $hostTs
}
