# Setup for Blue Archive Mario 64 Co-op on the Xbox 360 (sm64coopdx v1.4 port), started by Setup.bat.
# Builds a ready-to-copy game folder from this package, your own Super Mario 64 ROM and your own mod downloads.
# Nothing is downloaded or sent anywhere; your files are only read and copied. The result goes into a new 'ready' folder.

# The parameters are only for testing without questions; Setup.bat passes none.
param([string]$Rom = '', [string[]]$ModDirs = @(), [string]$Player = '', [string]$HostIp = '',
      [string]$OutDir = '', [switch]$NoPrompt)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
$pkg = $PSScriptRoot
$readyDir = if ($OutDir) { $OutDir } else { Join-Path $pkg 'ready' }
$out = Join-Path $readyDir 'sm64coopdx'
$log = New-Object System.Collections.Generic.List[string]

function Say([string]$text, [string]$color = 'Gray') { Write-Host $text -ForegroundColor $color; $log.Add($text) }
function Ask([string]$question, [string]$default) {
    if ($NoPrompt) { return $default }
    $a = Read-Host "$question [$default]"
    if ([string]::IsNullOrWhiteSpace($a)) { return $default } else { return $a.Trim() }
}
function AskYes([string]$question, [bool]$default) {
    $d = if ($default) { 'Y' } else { 'N' }
    return (Ask "$question (Y/N)" $d) -match '^[Yy]'
}
function Stop-Setup([string]$why) {
    Say ''; Say "Setup stopped: $why" 'Red'
    exit 1
}

Say '=================================================' 'Cyan'
Say ' Blue Archive Mario 64 Co-op for the Xbox 360 - setup' 'Cyan'
Say '=================================================' 'Cyan'
Say 'This puts the game, your ROM and your mods together into one folder,'
Say 'ready to copy to the 360. It asks for a few things on the way.'
Say ''

foreach ($need in 'default.xex', 'lang', 'palettes', 'dynos') {
    if (-not (Test-Path -LiteralPath (Join-Path $pkg $need))) { Stop-Setup "this folder is missing '$need'. Run Setup.bat from inside the unzipped package." }
}

# ---------------------------------------------------------------- 1. the ROM
Say 'Step 1 of 4: your Super Mario 64 ROM (USA version)' 'Yellow'
Say 'A window opens: pick your ROM file (.z64, .n64 or .v64).'
if (-not $Rom) {
    $dlg = New-Object System.Windows.Forms.OpenFileDialog
    $dlg.Title = 'Pick your Super Mario 64 (USA) ROM'
    $dlg.Filter = 'N64 ROM (*.z64;*.n64;*.v64)|*.z64;*.n64;*.v64|All files (*.*)|*.*'
    if ($dlg.ShowDialog() -ne 'OK') { Stop-Setup 'no ROM picked.' }
    $Rom = $dlg.FileName
}
$romBytes = [System.IO.File]::ReadAllBytes($Rom)
if ($romBytes.Length -ne 8388608) { Stop-Setup "that file is $($romBytes.Length) bytes; a Super Mario 64 ROM is 8,388,608 bytes (8 MB)." }
$magic = '{0:X2}{1:X2}{2:X2}{3:X2}' -f $romBytes[0], $romBytes[1], $romBytes[2], $romBytes[3]
switch ($magic) {
    '80371240' { $order = 'z64 (already the right byte order)' }
    '37804012' { for ($i = 0; $i -lt $romBytes.Length; $i += 2) { $t = $romBytes[$i]; $romBytes[$i] = $romBytes[$i + 1]; $romBytes[$i + 1] = $t }
                 $order = 'v64, converted to z64' }
    '40123780' { for ($i = 0; $i -lt $romBytes.Length; $i += 4) { $a = $romBytes[$i]; $b = $romBytes[$i + 1]
                     $romBytes[$i] = $romBytes[$i + 3]; $romBytes[$i + 1] = $romBytes[$i + 2]; $romBytes[$i + 2] = $b; $romBytes[$i + 3] = $a }
                 $order = 'n64, converted to z64' }
    default { Stop-Setup 'that file does not look like an N64 ROM.' }
}
$title = [System.Text.Encoding]::ASCII.GetString($romBytes, 0x20, 20).Trim()
$region = [char]$romBytes[0x3E]
if ($title -ne 'SUPER MARIO 64' -or $region -ne 'E') {
    Stop-Setup "the ROM says '$title', region '$region'. It must be Super Mario 64, USA version (region E)."
}
Say "  OK: Super Mario 64 (USA), $order." 'Green'
Say ''

# ---------------------------------------------------------------- 2. the mods
Say 'Step 2 of 4: your mods' 'Yellow'
Say 'Pick the folder(s) where your mods are: for example the folder you unzipped the'
Say 'Blue Archive download into, and the "mods" folder of your sm64coopdx PC copy'
Say '(Character Select comes with sm64coopdx). Sub-folders are searched too.'

# target folder name on the 360  ->  how to recognise it in a download (name starts with)
$wanted = [ordered]@{
    'character-select-coop'                  = @('character-select-coop')
    '[CS] BlueArchiveMain'                   = @('[CS] BlueArchiveMain')
    '[CS] BlueArchiveVol1[Abydos-Gehenna]'   = @('[CS] BlueArchiveVol1')
    '[CS] BlueArchiveVol2[Millennium]'       = @('[CS] BlueArchiveVol2')
    '[CS] BlueArchiveVol3[Trinity]'          = @('[CS] BlueArchiveVol3')
    '[CS] BlueArchiveVol4[SRT-Valkyrie-ETC]' = @('[CS] BlueArchiveVol4')
    '[CS] BlueArchiveVol5[Hyakkiyako]'       = @('[CS] BlueArchiveVol5[Hyakkiyako]')
    '[CS] BlueArchiveVol6[Arius]'            = @('[CS] BlueArchiveVol6')
    '[CS] BlueArchiveVol99[Shanhaijing-RW]'  = @('[CS] BlueArchiveVol99')
    '[CS] BlueArchiveEXCostumes'             = @('[CS] BlueArchiveEXCostumes')
    'BlueArchiveNPCs'                        = @('BlueArchiveNPCs')
    'BlueArchiveSoundReplacement'            = @('BlueArchiveSoundReplacement')
    'Dance4Moi'                              = @('Dance4Moi')
    'taunts.lua'                             = @('taunts.lua')
    'taunts-ex.lua'                          = @('taunts-ex.lua')
}
$found = @{}
$foundTime = @{}
$sources = @()
$queue = [System.Collections.Queue]::new(); $ModDirs | ForEach-Object { $_ -split "[;,]" } | Where-Object { $_ } | ForEach-Object { $queue.Enqueue($_) }
while ($true) {
    if ($queue.Count) { $picked = $queue.Dequeue() }
    elseif ($NoPrompt) { break }
    else {
        $fb = New-Object System.Windows.Forms.FolderBrowserDialog
        $fb.Description = 'Pick a folder that holds your mods (sub-folders are searched too)'
        if ($fb.ShowDialog() -ne 'OK') { break }
        $picked = $fb.SelectedPath
    }
    $sources += $picked
    $items = @(Get-Item -LiteralPath $picked) + @(Get-ChildItem -LiteralPath $picked -Recurse -Depth 3 -ErrorAction SilentlyContinue)
    foreach ($target in $wanted.Keys) {
        $isFile = $target.EndsWith('.lua')
        foreach ($it in $items) {
            if ($isFile -ne (-not $it.PSIsContainer)) { continue }
            $match = $false
            foreach ($start in $wanted[$target]) { if ($it.Name.StartsWith($start, [StringComparison]::OrdinalIgnoreCase)) { $match = $true } }
            if (-not $match) { continue }
            # the old pack's Vol5 (Hyakkiyako-Shanhaijing-RW) is not the tested one
            if ($target -like '*Vol5*' -and $it.Name -ne $target) { continue }
            # a mod folder has main.lua at its top; a wrapper folder of the same name is skipped (its inner one is found)
            $stamp = if ($isFile) { $it } else { Get-Item -LiteralPath (Join-Path $it.FullName 'main.lua') -ErrorAction SilentlyContinue }
            if (-not $stamp) { continue }
            # two copies of a mod (an old pack and a new one): the newer one wins
            if (-not $found.ContainsKey($target) -or $stamp.LastWriteTime -gt $foundTime[$target]) {
                $found[$target] = $it.FullName; $foundTime[$target] = $stamp.LastWriteTime
            }
        }
    }
    $missing = @($wanted.Keys | Where-Object { -not $found.ContainsKey($_) })
    Say "  Found $($found.Count) of $($wanted.Count) mods so far." 'Green'
    if ($missing.Count -eq 0) { break }
    Say '  Still missing:'
    $missing | ForEach-Object { Say "    $_" 'DarkYellow' }
    if (-not (AskYes '  Pick another folder to search?' $true)) { break }
}
$plaza = Join-Path $pkg 'mods\school-plaza'                 # when it comes with this package
if ($found.Count -eq 0) {
    Say '  No mods found. The game still works: you can Join friends (their game sends you their mods),' 'DarkYellow'
    Say '  but Blue Archive characters only appear when you Host if you have the mods.' 'DarkYellow'
    if (-not (AskYes '  Continue without mods?' $true)) { Stop-Setup 'no mods.' }
}
if (-not $found.ContainsKey('[CS] BlueArchiveMain') -or -not $found.ContainsKey('character-select-coop')) {
    Say '  Note: Blue Archive Main and Character Select are both needed for the Blue Archive characters.' 'DarkYellow'
}
Say ''

# ---------------------------------------------------------------- 3. choices
Say 'Step 3 of 4: a few choices' 'Yellow'
$name = if ($Player) { $Player } else { Ask 'Your player name' 'Player2' }
$name = ($name -replace '[^A-Za-z0-9 _\-]', '').Trim(); if (-not $name) { $name = 'Player2' }
# Solo, host or join is chosen in the game's menu (Host / Join). This only fills in the address the Join screen
# starts with, so joining needs no typing on the 360. It can still be changed there with the D-pad.
$hostIp = $HostIp
if (-not $hostIp -and -not $NoPrompt) {
    Say 'Will you JOIN a friend? This fills in the address on the game''s Join screen.'
    Say '  I = a friend over the internet (you will run Online-Play.bat on this PC)'
    Say '  H = a friend on your home network (you type their 360''s or PC''s address)'
    Say '  Enter = skip (solo, or you host; you can change this any time on the Join screen)'
    $net = Ask 'I, H or Enter' ''
    if ($net -match '^[Ii]') {
        # over the internet: the 360 joins this PC, where Online-Play.bat's relay passes it on
        $route = Get-NetRoute -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | Sort-Object RouteMetric | Select-Object -First 1
        $hostIp = (Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $route -and $_.InterfaceIndex -eq $route.InterfaceIndex } | Select-Object -First 1).IPAddress
        $ics = (Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.IPAddress -eq '192.168.137.1' } | Select-Object -First 1).IPAddress
        if ($ics -and (AskYes '  Is your 360 plugged straight into this PC with a cable (Internet Connection Sharing)?' $false)) { $hostIp = $ics }
        Say "  The Join screen will show this PC's address ($hostIp); Online-Play.bat passes it on to your friend." 'Green'
    } elseif ($net -match '^[Hh]') {
        $hostIp = Ask "Your friend's address on your home network" '192.168.1.50'
    }
}
$trim = AskYes 'Use the faster NPC set? (leaves out 19 detailed enemy/coin models that slow the 360 down a lot)' $true
$danceSwitch = AskYes 'Add the dance switch? (L + Y / L + X change dances with the controller)' $true
Say ''

# ---------------------------------------------------------------- 4. build
Say 'Step 4 of 4: putting it together' 'Yellow'
if (Test-Path -LiteralPath $out) {
    if (-not (AskYes "  $out already exists. Replace it?" $true)) { Stop-Setup 'the old ready folder was kept.' }
    Remove-Item -LiteralPath $out -Recurse -Force
}
New-Item -ItemType Directory -Force (Join-Path $out 'mods') | Out-Null
foreach ($item in 'default.xex', 'lang', 'palettes', 'dynos') {
    Copy-Item -LiteralPath (Join-Path $pkg $item) -Destination $out -Recurse
}
[System.IO.File]::WriteAllBytes((Join-Path $out 'baserom.us.z64'), $romBytes)
Say '  game files and ROM copied'

foreach ($target in $wanted.Keys) {
    if (-not $found.ContainsKey($target)) { continue }
    $src = $found[$target]
    $dst = Join-Path (Join-Path $out 'mods') $target
    if ($target.EndsWith('.lua')) {
        [System.IO.File]::Copy($src, $dst, $true)
    } else {
        $null = robocopy $src $dst /E /NFL /NDL /NJH /NJS /NP /R:1 /W:1
        if ($LASTEXITCODE -ge 8) { Stop-Setup "copying $target failed (robocopy code $LASTEXITCODE)." }
    }
    Say "  mod: $target"
}

if (Test-Path -LiteralPath $plaza) {
    Copy-Item -LiteralPath $plaza -Destination (Join-Path $out 'mods') -Recurse
    Say '  mod: school-plaza (from this package)'
}

# Blue Archive Main fix for multiplayer with Character Select (README, change 2)
$render = Join-Path $out 'mods\[CS] BlueArchiveMain\b-character_render.lua'
if (Test-Path -LiteralPath $render) {
    $text = [System.IO.File]::ReadAllText($render)
    if ($text -notmatch '_G\.charSelect ~= nil then return end') {
        $nl = if ($text.Contains("`r`n")) { "`r`n" } else { "`n" }
        $anchor = 'local i = network_local_index_from_global(o.globalPlayerIndex)'
        $at = $text.IndexOf($anchor)
        if ($at -ge 0) {
            $end = $text.IndexOf($nl, $at)
            $fix = "    -- private fix: with Character Select, other players' models are its job (by name); a remote modelId is the$nl" +
                   "    -- other machine's own model number, so setting it here fought Character Select (C stack overflow)$nl" +
                   "    if i ~= 0 and _G.charSelect ~= nil then return end$nl"
            $text = $text.Substring(0, $end + $nl.Length) + $fix + $text.Substring($end + $nl.Length)
            [System.IO.File]::WriteAllText($render, $text)
            Say '  Blue Archive Main: multiplayer fix added' 'Green'
        } else {
            Say '  Blue Archive Main: could not find where the fix goes (different version?): see README, change 2' 'DarkYellow'
        }
    } else { Say '  Blue Archive Main: fix already there' }
}

if ($trim) {
    $slow = 'amp','black_bobomb','blue_coin','blue_coin_no_shadow','boo_castle','boo','chuckya','enemy_lakitu','goomba',
            'heave_ho','king_bobomb','red_coin','red_coin_no_shadow','scuttlebug','spiny_ball','thwomp','whomp',
            'yellow_coin','yellow_coin_no_shadow'
    $n = 0
    foreach ($s in $slow) {
        $f = Join-Path $out "mods\BlueArchiveNPCs\actors\$($s)_geo.bin"
        if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f -Force; $n++ }
    }
    Say "  faster NPC set: $n slow models left out"
}
$switchSrc = Join-Path $pkg 'extras\Dance4Moi\a-xsdk-dance-switch.lua'
if ($danceSwitch -and $found.ContainsKey('Dance4Moi') -and (Test-Path -LiteralPath $switchSrc)) {
    Copy-Item -LiteralPath $switchSrc -Destination (Join-Path $out 'mods\Dance4Moi\')
    Say '  dance switch added'
}

# names the 360's hard drive can't take (42 characters at most): readme notes are removed, anything else is reported
$tooLong = @()
Get-ChildItem -LiteralPath (Join-Path $out 'mods') -Recurse | Sort-Object { $_.FullName.Length } -Descending | ForEach-Object {
    if ($_.Name.Length -gt 42) {
        if (-not $_.PSIsContainer -and $_.Extension -eq '.txt') {
            Remove-Item -LiteralPath $_.FullName -Force
            Say "  removed a readme note with a too-long name: $($_.Name)"
        } else { $tooLong += $_.FullName.Substring($out.Length + 1) }
    }
}
# loose notes at the top of mods\ are not needed either
Get-ChildItem -LiteralPath (Join-Path $out 'mods') -File -Filter '*.txt' | Remove-Item -Force

# start-up options
# (the game opens on its menu; the mods are switched on for when you Host)
$startArgs = @('--playername', $name, '--skip-intro')
foreach ($target in $wanted.Keys) { if ($found.ContainsKey($target)) { $startArgs += @('--enable-mod', $target) } }
if (Test-Path -LiteralPath $plaza) { $startArgs += @('--enable-mod', 'school-plaza') }
if ($hostIp) { $startArgs += @('--join-address', $hostIp) }
[System.IO.File]::WriteAllText((Join-Path $out 'xsdk-args.txt'), (($startArgs -join "`r`n") + "`r`n"))
Say "  start-up options written (player $name$(if ($hostIp) { ", Join screen address $hostIp" }))"

# compare with the tested files
$tested = @{}
$listFile = Join-Path $pkg 'mods-tested-md5.txt'
if (Test-Path -LiteralPath $listFile) {
    foreach ($line in [System.IO.File]::ReadAllLines($listFile)) {
        if ($line -match '^([0-9a-f]{32})\s+(\d+)  (.+)$') { $tested[$Matches[3]] = $Matches[1] }
    }
    Say '  comparing your mod files with the tested ones (takes a minute)...'
    $same = 0; $diff = @(); $extra = 0
    $modsDir = Join-Path $out 'mods'
    $md5 = [System.Security.Cryptography.MD5]::Create()
    Get-ChildItem -LiteralPath $modsDir -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($modsDir.Length + 1).Replace('\', '/')
        if ($tested.ContainsKey($rel)) {
            $s = [System.IO.File]::OpenRead($_.FullName)
            try { $h = -join ($md5.ComputeHash($s) | ForEach-Object { $_.ToString('x2') }) } finally { $s.Close() }
            if ($h -ne $tested[$rel] -and $rel -match '\.(lua|txt|json)$') {
                # the same text with Windows line endings counts as the same
                $text = [System.IO.File]::ReadAllBytes($_.FullName)
                $lf = New-Object System.Collections.Generic.List[byte]
                for ($j = 0; $j -lt $text.Length; $j++) { if (-not ($text[$j] -eq 13 -and $j + 1 -lt $text.Length -and $text[$j + 1] -eq 10)) { $lf.Add($text[$j]) } }
                $h = -join ($md5.ComputeHash($lf.ToArray()) | ForEach-Object { $_.ToString('x2') })
            }
            if ($h -eq $tested[$rel]) { $same++ } else { $diff += $rel }
        } else { $extra++ }
    }
    Say "  $same files are the same as the tested set, $($diff.Count) differ, $extra are not in it." $(if ($diff.Count) { 'DarkYellow' } else { 'Green' })
    if ($diff.Count) {
        Say '  Different files (another version of a mod?). It may still work; if something goes wrong, mention these:'
        $diff | Select-Object -First 15 | ForEach-Object { Say "    $_" 'DarkYellow' }
        if ($diff.Count -gt 15) { Say "    ... and $($diff.Count - 15) more (all in setup-report.txt)" }
    }
}

$report = Join-Path $readyDir 'setup-report.txt'
$log.Add(''); $log.Add('Different files:'); if ($diff) { $diff | ForEach-Object { $log.Add("  $_") } }
[System.IO.File]::WriteAllLines($report, $log)

Say ''
if ($tooLong.Count) {
    Say 'These names are too long for the 360 hard drive (42 characters at most); rename them before copying:' 'Red'
    $tooLong | ForEach-Object { Say "  $_" 'Red' }
}
Say '=================================================' 'Cyan'
Say ' Done!' 'Green'
Say " Your game folder: $out" 'Green'
Say ' Copy that whole sm64coopdx folder to the 360 hard drive (e.g. Hdd1:\sm64coopdx)'
Say ' and start default.xex from Aurora. The first start takes a little longer.'
Say ' In the game: Host = play (alone, or friends join you), Join = join a friend.'
Say ' After Host, the game freezes for 5 to 10 seconds while it loads the mods: that is normal.'
Say " A report of what was done: $report"
Say '=================================================' 'Cyan'
if (-not $NoPrompt) { Start-Process explorer.exe $readyDir }
