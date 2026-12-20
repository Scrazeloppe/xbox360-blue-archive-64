# Building

Everything builds on Linux. Ubuntu 22.04/24.04 and Ubuntu under WSL 2 on Windows both work. Work happens in
`~/sm64coopdx-360` (set `WORK=/some/path` to change it). Expect about 10 GB of disk space and 1 to 2 hours the
first time, most of it the cross compiler.

## 1. Packages

```bash
sudo apt-get update
sudo apt-get install -y build-essential bison flex texinfo libgmp-dev libmpfr-dev libmpc-dev \
    curl xz-utils patch python3 git cmake autoconf automake libtool pkg-config binutils
```

## 2. Build

```bash
bash scripts/build-all.sh
```

or step by step:

| Step | Does | Output |
|---|---|---|
| `01-fetch.sh` | Clones sm64coopdx (v1.4), xsdk, glslang-xenon and zlib at the pinned versions in `scripts/config.sh`, downloads Lua 5.3.5 (checks its SHA-256), applies `patches/`, copies `src/` into the game | `~/sm64coopdx-360/sm64coopdx`, `xsdk`, `glslang-xenon`, `zlib`, `lua-5.3.5` |
| `02-toolchain.sh` | Builds xsdk's GCC/binutils/newlib with xsdk's own script (it downloads the GNU sources and checks their hashes). Skipped if already built; set `XSDK_GCC=/path` to reuse one | `~/sm64coopdx-360/xsdk-gcc` |
| `03-xsdk.sh` | Builds `libxsdk.a` | `xsdk/build/libxsdk.a` |
| `04-libs.sh` | Cross-builds zlib, Lua 5.3.5 and glslang | `~/sm64coopdx-360/libs` |
| `05-game.sh` | Builds the game and makes the `.xex` (title ID `0x534D4344`) | `~/sm64coopdx-360/out/default.xex` |
| `06-package.sh` | Makes the player download: the game, its `lang`/`palettes`/`dynos` folders, `kit/`, `tools/` and the licenses | `~/sm64coopdx-360/out/sm64coopdx-360-blue-archive.zip` (attached to a release as `sm64coopdx-360-blue-archive-<build>.zip`) |

Logs are in `~/sm64coopdx-360/*.log`. Every step can be re-run on its own; `01-fetch.sh` resets the source trees.
Rebuilding after changing `src/`: copy it into `sm64coopdx/src/pc/xsdk/` again (or re-run `01-fetch.sh`), then
`05-game.sh`.

`05-game.sh` replaces the builder's home folder path (which the C library keeps in assert messages) with a neutral
one of the same length before making the `.xex`. The `symbols-sm64coopdx.elf` it also writes is for reading crash
addresses and still contains paths: don't publish it.

## Running

- **Console (Aurora, RGH/JTAG):** see the download's `README.txt`. The log goes to `default.log` beside the `.xex`.
- **Xenia Canary:** open `default.xex` from a game folder set up as for the console (for example the one `Setup.bat`
  makes). With `hid = "keyboard"` in Xenia's config, the keyboard acts as the controller. Xenia has no USB keyboard
  for chat and no network to other machines, so Join can't be tested there; the game folder is read-only.

## Start-up options

The game reads its command line from `xsdk-args.txt` beside `default.xex`, one word per line (the same options as
the PC version: `--server 7777`, `--client <ip> 7777`, `--playername <name>`, `--enable-mod <folder>`,
`--skip-intro`), plus the port's own `--join-address <ip[:port]>`, which only fills in the Join screen. Without
`--server` or `--client` the game opens on its main menu, where the player chooses Host or Join.

A few files beside the `.xex` switch on test features, for example `xsdk-test-keyboard.txt` (types a test chat
message, for Xenia) and `net_log.txt` (sends the log over the network to a PC on the home network, for console
testing). They are never in the download.

## How the port works

- **Renderer** (`gfx_xsdk.cpp`): sm64coopdx's display lists go to the Xenos GPU through xsdk. Shaders are written in
  GLSL and compiled on the console by glslang. A second hardware thread replays the display lists while the game
  thread runs the next frame (`xsdk_gfx_split.h`), with AltiVec (VMX) code for vertices and triangles.
- **Audio** (`audio_xsdk.c`, `xsdk_mixer_vmx.h`): the game's mixer, sped up with VMX, feeds xsdk's audio output on
  its own thread.
- **Big-endian fixes:** sm64coopdx assumes a little-endian PC. The patches convert ROM data, DynOS model files
  (`.bin`), sound tables, network packets (`xsdk_packet_le.c`: the wire format stays the PC's, so 360s and PCs play
  together). Lua is patched to load `.luac` files made on a PC.
- **Network** (`xsdk_net_socket.c`): direct UDP sockets with a receive thread. CoopNet and Discord are compiled out.
- **Controller and keyboard** (`controller_xsdk.c`, `xsdk_keyboard.c`): XInput-style pad, and USB keyboard keys
  turned into the game's key events for chat.
- **Start-up** (`xsdk_platform.c`, `xsdk_splash.c`): finds the game folder, reads `xsdk-args.txt`, shows a loading
  picture (`loading.bin`, else xsdk's logo), writes `default.log`.
- **Menus** (in `patches/sm64coopdx-v1.4.patch`): the game opens on sm64coopdx's main menu. On the 360, Host skips
  the port-forwarding notice (Host is also how you play alone), and the Join screen gets four D-pad number bars for
  the address (`djui_panel_join_direct.c`), pre-filled from `--join-address`.
