# UDP relay for sm64coopdx between two homes over a private network (Tailscale), so no router ports are opened.
# It listens on one address and passes every packet on to a target; replies go back to whoever sent. Each sender
# gets its own outgoing socket, so several players can go through one relay.
#
#   Host's PC   (its console hosts):  -Listen <this PC's Tailscale IP>   -Target <host console's IP>
#   Joiner's PC (its console joins):  -Listen <this PC's home-network IP> -Target <host PC's Tailscale IP>
#   The joiner's console then joins <joiner PC's home-network IP> (in the game: Join), port 7777.
#
# Usage: powershell -ExecutionPolicy Bypass -File udp-relay.ps1 -Listen 100.101.102.103 -Target 192.168.1.20
#        [-ListenPort 7777] [-TargetPort 7777]
#   -Listen tailscale : this PC's Tailscale address;  -Listen lan : this PC's home-network address.
# Stop with Ctrl+C or by closing the window. Nothing is logged to disk; a status line is printed every 10 seconds.
param(
    [Parameter(Mandatory = $true)][string]$Listen,
    [Parameter(Mandatory = $true)][string]$Target,
    [int]$ListenPort = 7777,
    [int]$TargetPort = 7777,
    [int]$IdleSeconds = 60
)
$ErrorActionPreference = 'Stop'

# Clicking in a console window ("QuickEdit" select mode) pauses its program until Esc: turn that off for this window
try {
    Add-Type -Namespace Relay -Name Con -MemberDefinition @'
[DllImport("kernel32.dll")] public static extern System.IntPtr GetStdHandle(int h);
[DllImport("kernel32.dll")] public static extern bool GetConsoleMode(System.IntPtr h, out uint m);
[DllImport("kernel32.dll")] public static extern bool SetConsoleMode(System.IntPtr h, uint m);
'@
    $h = [Relay.Con]::GetStdHandle(-10); $m = 0
    if ([Relay.Con]::GetConsoleMode($h, [ref]$m)) { $null = [Relay.Con]::SetConsoleMode($h, ($m -band (-bnot 0x40)) -bor 0x80) }
} catch { }
$SIO_UDP_CONNRESET = -1744830452   # stop Windows from failing receives after an ICMP "port unreachable"

function New-Udp([System.Net.IPEndPoint]$bindTo) {
    $u = New-Object System.Net.Sockets.UdpClient($bindTo)
    $null = $u.Client.IOControl($SIO_UDP_CONNRESET, [byte[]](0, 0, 0, 0), $null)
    $u.Client.ReceiveBufferSize = 1MB
    return $u
}

function Find-Address([string]$what) {
    $ips = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.IPAddress -notlike '169.254.*' -and $_.IPAddress -ne '127.0.0.1' }
    $ts = $ips | Where-Object { $_.IPAddress -match '^100\.(6[4-9]|[7-9][0-9]|1[01][0-9]|12[0-7])\.' }
    if ($what -eq 'tailscale') {
        if (-not $ts) { throw 'No Tailscale address found: is Tailscale running and signed in?' }
        return @($ts)[0].IPAddress
    }
    # home network: the address on the interface of the default route (not Tailscale)
    $route = Get-NetRoute -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | Sort-Object RouteMetric | Select-Object -First 1
    $lan = $ips | Where-Object { $route -and $_.InterfaceIndex -eq $route.InterfaceIndex }
    if (-not $lan) { throw 'No home-network address found.' }
    return @($lan)[0].IPAddress
}
if ($Listen -in 'tailscale', 'lan') { $Listen = Find-Address $Listen }

$listenEp = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Parse($Listen), $ListenPort)
$targetEp = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Parse($Target), $TargetPort)
$front = New-Udp $listenEp
$peers = @{}    # "ip:port" of a sender -> @{ Udp; From; Last; Up; Down }
$bySock = @{}   # outgoing socket -> its peer
Write-Host "Relay: $Listen`:$ListenPort  ->  $Target`:$TargetPort   (Ctrl+C to stop)" -ForegroundColor Cyan

$nextStatus = [DateTime]::Now.AddSeconds(10)
$from = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, 0)
try {
    while ($true) {
        $ready = New-Object System.Collections.ArrayList
        $null = $ready.Add($front.Client)
        foreach ($p in $peers.Values) { $null = $ready.Add($p.Udp.Client) }
        [System.Net.Sockets.Socket]::Select($ready, $null, $null, 500000)   # wait up to 0.5 s

        foreach ($s in $ready) {
            if ($s -eq $front.Client) {
                while ($front.Available -gt 0) {
                    $data = $front.Receive([ref]$from)
                    $key = $from.ToString()
                    $p = $peers[$key]
                    if (-not $p) {
                        $udp = New-Udp (New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, 0))
                        $p = @{ Udp = $udp; From = $from; Last = [DateTime]::Now; Up = 0; Down = 0 }
                        $peers[$key] = $p; $bySock[$udp.Client] = $p
                        $from = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, 0)
                        Write-Host "$(Get-Date -Format HH:mm:ss) new player: $key" -ForegroundColor Green
                    }
                    $null = $p.Udp.Send($data, $data.Length, $targetEp)
                    $p.Up++; $p.Last = [DateTime]::Now
                }
            } else {
                $p = $bySock[$s]
                $back = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, 0)
                while ($p.Udp.Available -gt 0) {
                    $data = $p.Udp.Receive([ref]$back)
                    $null = $front.Send($data, $data.Length, $p.From)
                    $p.Down++; $p.Last = [DateTime]::Now
                }
            }
        }

        $now = [DateTime]::Now
        if ($now -ge $nextStatus) {
            $nextStatus = $now.AddSeconds(10)
            foreach ($key in @($peers.Keys)) {
                $p = $peers[$key]
                if (($now - $p.Last).TotalSeconds -gt $IdleSeconds) {
                    Write-Host "$(Get-Date -Format HH:mm:ss) player gone (quiet $IdleSeconds s): $key" -ForegroundColor DarkYellow
                    $bySock.Remove($p.Udp.Client); $p.Udp.Close(); $peers.Remove($key)
                } else {
                    Write-Host "$(Get-Date -Format HH:mm:ss) $key  sent $($p.Up)  received $($p.Down) packets"
                }
            }
            if ($peers.Count -eq 0) { Write-Host "$(Get-Date -Format HH:mm:ss) waiting for players..." -ForegroundColor DarkGray }
        }
    }
} finally {
    foreach ($p in $peers.Values) { $p.Udp.Close() }
    $front.Close()
}
