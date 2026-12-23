Blue Archive Mario 64 Co-op for the Xbox 360 - build x83
=========================================================

Super Mario 64 co-op with the Blue Archive character packs, on an RGH/JTAG Xbox 360: a
homebrew port of sm64coopdx v1.4, the Super Mario 64 co-op fan project.
It runs from a folder on the console's hard drive and is started from Aurora (or any
dashboard that can launch a default.xex). It is not made or supported by the sm64coopdx
team, by Nintendo, by NEXON Games/Yostar, or by the makers of any mod.

Source code, updates and the build guide: https://github.com/Scrazeloppe/xbox360-blue-archive-64
New versions: https://github.com/Scrazeloppe/xbox360-blue-archive-64/releases/latest
The port's own files are under the MIT License; licenses\ lists the licenses of
everything else inside default.xex.

Not included (you need your own)
--------------------------------
* The game ROM: Super Mario 64 (USA), a .z64 file, renamed to  baserom.us.z64
* Mods, except the School Plaza, which is in the mods folder. Joining someone else's game works without mods: the
  host's game sends you its mod files when you join (big mod packs can take a while
  the first time; after that they are kept).

New in x83
----------
* Custom worlds made for sm64coopdx on a PC (mods with .lvl level files) load on the 360.
  Older builds can't load them, so every 360 needs x83 to join a host who uses one.
* The School Plaza, a hangout world to meet your friends in (see below).
To update from x82: copy  default.xex  from this folder over the one in your sm64coopdx
folder on the console, and  mods\school-plaza  into its  mods  folder. Everything else can
stay as it is. Then switch the plaza on once: Host -> Mods.

The School Plaza
----------------
A hangout world for you and your friends. When you host, switch on "School Plaza" in
Host -> Mods (Setup does this for you). Get there through the green pipe ahead of where
you start in the castle grounds, or with the chat command /plaza.
    Z by a bench or cafe stool     sit down (move, jump or punch: stand up)
    hold X + the stick             emotes and quick messages (LB / RB: switch)
    Z by the vending machines      a drink or a snack; B to have some
    Z by the jukebox               pick a song for everyone (needs songs, see below)
    D-pad up                       close-up of your character; again: closer; again: back
    right stick in the close-up    turn round your character
It slowly turns from day to night. Chat messages show in bubbles over the speaker's head.
No music comes with it: the jukebox only plays songs from a dance mod made for it.

The easy way: Setup.bat (Windows)
---------------------------------
Double-click  Setup.bat  in this folder. It asks for:
  1. your Super Mario 64 (USA) ROM: .z64, .n64 or .v64 (it converts and renames it),
  2. the folder(s) with your mods: the folder you unzipped the Blue Archive download
     into, then the "mods" folder of your sm64coopdx PC copy (for Character Select).
     Sub-folders are searched; if a mod is found twice, the newer copy is used,
  3. your player name, and (optional) the address of a friend you will join: it is then
     already filled in on the game's Join screen. Press Enter to skip,
  4. two yes/no choices (Enter = yes): the faster NPC set and the dance switch.
It then builds a finished folder,  ready\sm64coopdx , with the game, your ROM, the
mods (with changes 1 to 4 under "Mods: the tested Blue Archive set" already made, and
the too-long readme names removed) and xsdk-args.txt, and opens it. Copy that whole
sm64coopdx folder to the 360's hard drive (Hdd1:\sm64coopdx\) and start default.xex
from Aurora. It also compares your mod files with the tested set and lists any that
differ in  ready\setup-report.txt . Nothing is downloaded or sent anywhere, and the
package's own files are not changed (everything goes into the new "ready" folder). Run
it again any time to rebuild that folder.

If Windows shows "Windows protected your PC", click "More info", then "Run anyway".

Setting it up by hand
---------------------
1. Copy this whole folder to the console's hard drive, for example  Hdd1:\sm64coopdx\
2. Put your ROM in that folder, next to default.xex, and rename it to exactly:

       baserom.us.z64

   The folder then looks like this:

       Hdd1:\sm64coopdx\
           default.xex
           baserom.us.z64      <- the ROM goes here
           xsdk-args.txt
           lang\
           palettes\
           dynos\
           mods\

   It must be the USA version of Super Mario 64 as a .z64 file. A ROM ending in .n64
   or .v64 has a different byte order: convert it to .z64 first (a ROM tool can do
   this); renaming it alone won't work.
3. In Aurora, add the folder as a game location (or browse to it) and start default.xex.
4. Without Setup.bat the mods are not switched on yet: in the game, Host -> Mods, tick them.

The first start takes longer while the game reads the ROM and checks the mods.

Solo or multiplayer: the game's menu
------------------------------------
The game opens on its main menu. Nothing about hosting or joining is set up beforehand:
* Host: starts the game. Playing alone? Choose Host, then Host again. Friends can join
  you while you play.
* Join: joins a friend. Set the friend's address, then Join. Without a keyboard, use
  the four number bars under the address box: pick one with the D-pad, press A, then
  left / right, then B. The game remembers the last address you joined.

After you choose Host, the game freezes for 5 to 10 seconds while it loads the mods.
That's normal: wait and it starts.

Picking your Blue Archive character (controller)
------------------------------------------------
1. In the game, press START to pause.
2. Press Z (the left trigger): Character Select opens ("Z Button - Character Select"
   at the top right of the pause screen).
3. Move through the list with the D-pad or the stick (bottom left shows, e.g., 1/162).
4. Press A to pick the highlighted character. START opens Character Select's options,
   B closes it.
With a keyboard or chatpad you can also type  /char-select  in the chat.

Start-up options: xsdk-args.txt
-------------------------------
The game reads its start-up options from  xsdk-args.txt  in its folder, one word per
line (the same options the PC version takes on its command line). Setup.bat writes it;
you don't need to touch it. It can hold:
      --playername  then your name
      --skip-intro
      --enable-mod  then a folder in mods\   (switches that mod on for Host)
      --join-address  then an address        (fills in the Join screen; does not connect)
The old  --server 7777  or  --client <address> 7777  lines still work: the game then
hosts or joins straight away instead of opening on its menu.

Playing together
----------------
The game connects the two machines directly (no online service).

* Same house: both consoles on the same network. The host chooses Host; the friend
  chooses Join with the host console's IP address (Aurora shows it, or look in your
  router's list of devices).
* Over the internet: use Tailscale and Online-Play.bat (no router settings, no open
  ports). Step by step: Online-Play.txt in this folder.
* A PC running the Windows version of sm64coopdx v1.4 can join a 360 host and host a
  360 the same way (Join -> Direct connection, port 7777).

Since build x80, a hosting 360 no longer freezes when a joiner's answers get lost on
the way (it used to run out of memory resending the mod list).

What the game writes down: default.log, beside default.xex, notes how the game runs
(speed, memory, mods loaded, network connections and their IP addresses) for finding
problems. It stays on your console. Chat and typed keys are not recorded.

Versions: everyone must be on v1.4
----------------------------------
This port is sm64coopdx v1.4. Players can only play together on the same version:
when someone joins, the game compares versions and turns away a different one
("version mismatch"), because the network messages change between versions.

* On the Xbox 360, this build is the only version: the official sm64coopdx downloads
  are for PC and other systems, not the 360. Keep this build on both consoles.
* 360 with 360 (both on this build): same version, so they can play together (tested
  over the internet, see below).
* A PC joining a 360 (or hosting one): the PC needs sm64coopdx v1.4 too. A newer PC
  version will not connect to this build. Older releases can be downloaded from the
  sm64coopdx releases page; pick the one named v1.4.
* Mods: newer versions of Character Select or of character packs may use features that
  only newer sm64coopdx versions have, and can show script errors on v1.4. Use the same
  mod versions as the host; when you join, the host's game sends you its copies anyway.
* A newer sm64coopdx on the 360 would need a new port of that version, made for both
  consoles (and any PC) at the same time.

Mods: the tested Blue Archive set
---------------------------------
This build was tested with the mods below, all 15 enabled together (Setup.bat
switches them on). Other versions may work, but if something goes wrong, compare with this
set first. mods-tested-md5.txt lists every tested file with its MD5 and size.

  Mod (as named in the game)                Version tested
  ---------------------------------------   -------------------------------------------
  Character Select                          v1.14.1 (the copy bundled with sm64coopdx
                                            v1.4, in its mods folder)
  [CS] Blue Archive Main                    1.0.9
  [CS] Blue Archive Vol. 1, 2, 3, 4, 5, 6,  The pack released with Main 1.0.9: the one
       Vol. 99 and Pack EX Costumes         with Vol. 99 (Shanhaijing-RW) split off
                                            from Vol. 5. 161 characters in total.
  Blue Archive NPCs + Items                 from the same release (models trimmed, below)
  BA Custom NPC Sound Replacement           from the same release
  Dance4Moi Public                          from the same release (21 dances); the
                                            original .luac files work on this build
  TauntsV3 (taunts.lua)                     from the same release
  Taunts: The insult expansion              from the same release (taunts-ex.lua)

Changes the 360 needs (make them to your own copy of the mods):

1. Folder names: the 360's hard drive (FATX) allows 42 characters at most per name.
   Rename two folders (no mod refers to its own folder name):
       [CS] BlueArchiveVol1[Abydos-Gehenna-Highlander]  ->  [CS] BlueArchiveVol1[Abydos-Gehenna]
       [CS] BlueArchiveVol4[SRT-Valkyrie-WildHunt-ETC]  ->  [CS] BlueArchiveVol4[SRT-Valkyrie-ETC]
   Both players should use the same folder names.

   Some readme text files in the packs also have names that are too long. The upload
   then stops with "Could not create file". They are only notes from the mod authors,
   so delete them from your copy before uploading (or click Skip for them, not
   "Skip all"):
       BlueArchiveNPCs\Koopa The Quick Variations\Himari as Koopa The Quick\
           Put the .bin file inside actors folder and replace the .lua files with
           these. Remove sumire2_geo as well.txt
       BlueArchiveNPCs\Koopa The Quick Variations\Sumire as Koopa The Quick (Default)\
           Put the .bin file inside actors folder and replace the .lua files with
           these.txt
       the install notes beside the packs, if you copied them into mods:
           [README] DELETE OLD PACKS BEFORE INSTALLING.txt,
           [ReadMe] Place everything inside mods folder.txt,
           and the same notes in other languages ([LEEME] ..., Japanese, Korean,
           Chinese)
   If an upload error names a folder instead of a .txt file, stop and rename that
   folder as above: skipping a folder leaves its characters out.

2. Blue Archive Main with Character Select in multiplayer: in
   mods\[CS] BlueArchiveMain\b-character_render.lua, in the function set_model, right
   after the line that starts with  local i = network_local_index_from_global  add:

       if i ~= 0 and _G.charSelect ~= nil then return end

   Without it, Blue Archive Main and Character Select keep changing the other player's
   model back and forth ("script errors", C stack overflow, about 2 fps). This happens
   on PC too. Only the host's copy matters when you join (the host sends its files).

3. Optional, for speed: Blue Archive NPCs replaces many enemies and coins with detailed
   models, which slows the 360 down a lot in busy levels (Bob-omb Battlefield ran at
   18-20 fps). The tested copy leaves out these files from BlueArchiveNPCs\actors\
   (the game then uses the original models for those):
       amp, black_bobomb, blue_coin, blue_coin_no_shadow, boo_castle, boo, chuckya,
       enemy_lakitu, goomba, heave_ho, king_bobomb, red_coin, red_coin_no_shadow,
       scuttlebug, spiny_ball, thwomp, whomp, yellow_coin, yellow_coin_no_shadow
   (each file is <name>_geo.bin).

4. Optional, dances from the controller: Dance4Moi picks a dance with the chat command
   /d <number>, which needs a keyboard (see "USB keyboard" below). Copy extras\Dance4Moi\a-xsdk-dance-switch.lua
   into mods\Dance4Moi\: then L + Y = next dance, L + X = previous dance. Both players
   should have it or not have it (it is part of the mod's files).

After changing or updating mod files, the game notices the changed files at its next
start (that start takes a little longer).

USB keyboard (chat)
-------------------
A USB keyboard plugged into the 360 (or the controller's chatpad) types into the game's
chat: press Enter to open the chat, type, then Enter to send. Chat commands work too,
for example  /d 5  (dance 5) or  /dbgm off  (dance songs off).

Loading picture
---------------
While the game starts, it shows xsdk's logo. To show your own picture instead, put a
file named  loading.bin  next to default.xex (made from any picture by the port's
tools\gen-splash-image.py, which needs Python 3 and Pillow on a PC:
    py tools\gen-splash-image.py mypicture.png loading.bin ).

Things to know
--------------
* Tested: 360 with a Windows PC on a home network, both ways, with Character Select and
  15 character mods (characters, costumes, voices, dances, chat), and 360 with 360
  over the internet with Tailscale and Online-Play.bat (builds x79 and x77). Build x82
  (menu start, Join screen number bars) tested on a real console and in Xenia.
* Precompiled mod scripts (.luac) made on a PC work on this port.
* Where to connect is chosen in the game: Join, then the address.
