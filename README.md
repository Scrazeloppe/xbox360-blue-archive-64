<p align="center">
  <img src="docs/cover.png" alt="Super Momoi 64 cover: Momoi flying over the Super Momoi 64 logo" width="400">
</p>

# Blue Archive Mario 64 Co-op for the Xbox 360

Super Mario 64 online co-op on a modded Xbox 360, with the **Blue Archive** character packs: 161 Blue Archive
students to play as, with their voices, costumes, dances and taunts, and Blue Archive NPCs in the levels.

This is a homebrew port of [sm64coopdx](https://sm64coopdx.com) v1.4 to the Xbox 360. It runs from Aurora (or any
dashboard that can start a `default.xex`) and plays alone, or online with other 360s and with PCs.

**[⬇ Download the latest release](https://github.com/Scrazeloppe/xbox360-blue-archive-64/releases/latest)**

This isn't made or supported by the sm64coopdx team, Nintendo, NEXON Games/Yostar, or the makers of any mod. Please
don't report problems with this port to them.

## Features

**Playing**
- Starts on the game's own menu: **Host** to play (alone, or with friends joining you), **Join** to join a friend.
  Nothing to decide on a PC beforehand.
- Single player and online co-op with other Xbox 360s and cross-play with PCs running sm64coopdx v1.4.
- Join a friend with just the controller: the Join screen has four number bars you set with the D-pad, so no
  keyboard is needed. It remembers the last address, and `Setup.bat` can fill it in for you.
- Internet play without router settings or open ports, through [Tailscale](https://tailscale.com) and the included
  `Online-Play.bat`. Same-house play works directly.
- Joining players don't need the mods: the host's game sends them when they join.
- Chat with a USB keyboard or a controller chatpad.
- Mostly 60 fps; the busiest scenes with detailed character models run at 40 to 55.

**Mods**
- Runs Lua mods like the PC version, including precompiled `.luac` files made on a PC.
- Loads custom worlds made for sm64coopdx on a PC (mods with `.lvl` level files), new in x83.
- Comes with **School Plaza**, a hangout world to meet your friends in: benches and cafe seats, emotes and quick messages (hold X), speech bubbles for the chat, vending machines, a dance stage, a close-up camera (D-pad up) and a slow day and night. Take the green pipe in the castle grounds, or type `/plaza`.
- Tested with the full Blue Archive set, 15 mods at once: Character Select, Blue Archive Main, Vol. 1–6, Vol. 99,
  EX Costumes, Blue Archive NPCs + Items, BA Custom NPC Sound Replacement, Dance4Moi (21 dances) and both Taunts mods.
- Dances from the controller: **L + Y** next dance, **L + X** previous dance (an add-on for Dance4Moi, included).

**Setup**
- `Setup.bat` builds the finished 360 folder for you. It:
  - checks your ROM and converts `.n64` / `.v64` to `.z64`,
  - finds your mods,
  - makes the changes the 360 needs: shorter folder names, the Blue Archive Main multiplayer fix, an optional faster
    NPC set and the dance switch,
  - compares your mod files with the tested set.
- Settings and saves are kept on the console (`Hdd1:\SM64CoopSaves`).
- Optional custom loading picture (`tools/gen-splash-image.py`).

**Not included in this port:** sm64coopdx's online lobby service (CoopNet; you join by address), Discord features, and
volume settings for individual mods.

## 1. What you need

| What | Where to get it |
|---|---|
| A modded Xbox 360 (RGH or JTAG) with [Aurora](https://phoenix.xboxunity.net) or another homebrew dashboard | A normal (retail) 360 can't run it |
| A Windows PC | Runs `Setup.bat` once, and `Online-Play.bat` for internet play |
| **This game:** `sm64coopdx-360-blue-archive-x83.zip` | [Releases](https://github.com/Scrazeloppe/xbox360-blue-archive-64/releases/latest) |
| **Super Mario 64 (USA) ROM**, from your own cartridge | Not included. A `.z64`, `.n64` or `.v64` file |
| **Character Select** v1.14.1 | Comes with [sm64coopdx v1.4 for PC](https://github.com/coop-deluxe/sm64coopdx/releases/tag/v1.4), in its `mods` folder |
| **Blue Archive packs:** Blue Archive Main 1.0.9, Vol. 1–6, Vol. 99, EX Costumes, Blue Archive NPCs + Items, BA Custom NPC Sound Replacement, Dance4Moi, TauntsV3, Taunts: The insult expansion | [[CS/CMD] Blue Archive mod on GameBanana](https://gamebanana.com/mods/478354) (the release with Main 1.0.9, where Vol. 99 is split off from Vol. 5) |
| **Tailscale**, only for playing over the internet, on each player's PC | [Download Tailscale](https://tailscale.com/download) (free) |
| *Optional:* a USB keyboard or a controller chatpad | For the in-game chat |

No game files are included here, and no mods except our own School Plaza: you bring your own ROM, and the other mods come from their creators.

## 2. Set up the game (once)

1. Download `sm64coopdx-360-blue-archive-x83.zip` from the
   [latest release](https://github.com/Scrazeloppe/xbox360-blue-archive-64/releases/latest) and unzip it on your
   Windows PC.
2. Double-click **`Setup.bat`** in the unzipped folder. It asks for:
   - your Super Mario 64 ROM,
   - the folder(s) with your mods: where you unzipped the Blue Archive download, and the `mods` folder of your
     sm64coopdx PC copy (for Character Select),
   - your player name,
   - optionally, the address of a friend you'll join. You can skip this: see [Multiplayer](#3-multiplayer).

   It builds a finished folder, `ready\sm64coopdx`, and opens it. It doesn't change the game or download anything:
   it copies your ROM and mods next to the game and makes the small changes the 360 needs.
3. Copy that whole `sm64coopdx` folder to the 360's hard drive, for example `Hdd1:\sm64coopdx\` (by FTP or USB).
4. In Aurora, start `default.xex` from that folder. The first start takes a little longer.

The game opens on its main menu:

| Menu | What it does |
|---|---|
| **Host** | Starts the game. **Playing alone? Choose Host, then Host again.** Friends can join you while you play. |
| **Join** | Joins a friend's game (see below). |
| **Options** | Controls, display, sound, your name and character. |

**After you choose Host, the game freezes for 5 to 10 seconds** while it loads the mods. That's normal: wait and it
starts.

### Picking your Blue Archive character (controller)

1. In the game, press **START** to pause.
2. Press **Z** (the left trigger): Character Select opens. It shows "Z Button – Character Select" at the top right of
   the pause screen.
3. Move through the list with the **D-pad** or **stick**. The number at the bottom left shows where you are, for
   example *1/162*.
4. Press **A** to pick the highlighted character. **START** opens Character Select's options, and **B** closes it.

With a keyboard or chatpad, you can also type `/char-select` in the chat.

If Windows says "Windows protected your PC" when you start `Setup.bat`, click **More info**, then **Run anyway**.
Without Windows, see the `README.txt` in the download to set the folder up by hand.

## 3. Multiplayer

Every player needs the game set up as above. **Everyone must be on sm64coopdx v1.4**: PC players use the
[Windows v1.4 release](https://github.com/coop-deluxe/sm64coopdx/releases/tag/v1.4), as newer PC versions can't
connect. Only the host needs the mods: joining players get them from the host when they join (the first time takes a
while so it is still recommended to have the mods already beforehand).

**Typing the address:** the Join screen has the address box and four number bars under it. Without a keyboard, pick a
bar with the D-pad, press **A**, then **left / right** to change the number, and **B** when it's right. If you gave
Setup.bat an address, it's already filled in. The game remembers the last address you joined.

### Same house (same home network)

1. **Host:** start the game, choose **Host**, then **Host**. Tell your friend your 360's IP address (Aurora shows it,
   for example `192.168.1.20`).
2. **Friend:** start the game, choose **Join**, set the host's address, choose **Join**.

A PC player joins with *Join → Direct connection → the 360's address, port 7777*, or hosts with *Host* and gives the
360 player the PC's address.

### Over the internet (Tailscale + Online-Play.bat)

Your 360 can't run Tailscale itself, so each player's **PC passes the game along**:

```
your 360  ⇄  your PC  ⇄  Tailscale  ⇄  your friend's PC  ⇄  your friend's 360
```

`Online-Play.bat` (in the download) is that link. It only runs on the PC while you play; it doesn't change anything
on the 360.

**Once:**
1. Both players [install Tailscale](https://tailscale.com/download) on their PC and sign in.
2. **Host:** share your PC with your friend: [login.tailscale.com](https://login.tailscale.com) → Machines → your PC →
   **…** → **Share** → copy the link and send it. **Friend:** open the link and accept it.
3. The first time you run `Online-Play.bat`, Windows asks to add a firewall rule for the game: say **Yes**.

**Each time you play:**

| Host | Friend (joins) |
|---|---|
| 1. Double-click `Online-Play.bat`, choose **1** (my 360 hosts). The first time, type your 360's IP address (Aurora shows it). | 1. Double-click `Online-Play.bat`, choose **2** (my 360 joins), and pick the host's PC from the list. It shows **your own PC's address** (for example `192.168.1.30`). |
| 2. On the 360: **Host → Host**. | 2. On the 360, once the host is playing: **Join**, set **your own PC's address** from step 1 ***NOT*** your friend's address as we use your own pc for the Tailscale relay, then **Join**. |
| Keep the Online-Play window open until you're done. | Keep the Online-Play window open until you're done. |

The joining 360 connects to **its own PC**, not to the host: Online-Play.bat on that PC passes it on. If you answered
**I** in Setup.bat, that address is already filled in on the Join screen.

If you are instead playing on PC over the internet you only need Tailscale and the host's share: *Join → Direct connection → the host's Tailscale
address (100.x.x.x), port 7777*.

More detail and fixes for common problems: `Online-Play.txt` in the download. Only play with people you trust: the
host's mods run on the joiners' consoles.

## 4. Credits and licenses

- 360 port: **[Nai Desu](https://github.com/NaiDesu119)**
- Testing and maintenance: **Scrazeloppe**
- [sm64coopdx](https://github.com/coop-deluxe/sm64coopdx) and its team, building on sm64ex and the Super Mario 64
  decompilation project
- The Blue Archive character packs, NPCs, sounds, Dance4Moi and Taunts: their creators
  ([HerosLight](https://gamebanana.com/mods/478354)).
  [Character Select](https://github.com/Squishy6094/character-select-coop) by Squishy6094
- [xsdk](https://github.com/xenosworks/xsdk) (MIT), [glslang-xenon](https://github.com/xenosworks/glslang-xenon),
  and [libultraship-xenon](https://github.com/xenosworks/libultraship-xenon), whose renderer showed the way
- [Lua](https://www.lua.org) 5.3.5 (MIT) and [zlib](https://zlib.net)
- The Xenia emulator's documentation of the console

The port's own work (`src/`, `scripts/`, `kit/`, `tools/` and the changes in `patches/`) is under the
[MIT License](LICENSE). sm64coopdx itself is not covered by that license: its code, and the parts of it in the patches
and in `default.xex`, remain its authors'. xsdk, glslang, Lua, zlib and newlib have their own licenses; the download
includes them in `licenses\`. The Blue Archive packs and other mods keep their creators' terms and are not distributed here.

Super Mario 64 is a trademark of Nintendo. Blue Archive is a trademark of NEXON Games / Yostar. This project is not
affiliated with or endorsed by either.

## Building it yourself

See [BUILDING.md](BUILDING.md): everything builds on Linux or WSL with the open-source
[xsdk](https://github.com/xenosworks/xsdk). No Microsoft SDK is used. The repository holds:

| Folder | What |
|---|---|
| `src/` | The port's platform layer: renderer (Xenos GPU), audio, controller, keyboard, network sockets, start-up |
| `patches/` | Changes to sm64coopdx v1.4 (incl. the Join screen's number bars), to xsdk, and to Lua 5.3.5 |
| `scripts/` | Build scripts: fetch, toolchain, libraries, game, download package |
| `kit/` | The rest of the player download: Setup.bat, Online-Play.bat, README.txt, the dance switch, the School Plaza mod |
| `tools/` | `gen-splash-image.py`: makes a custom loading picture (`loading.bin`) |
