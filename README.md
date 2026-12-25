<h1 align=center>re_tasm2-nx</h1>

<p align=center><img src="docs/icon.jpg" width="160" alt="The Amazing Spider-Man 2"></p>

<p align=center>An unofficial Nintendo Switch port of <b>The Amazing Spider-Man 2</b> (Xbox 360), made by static recompilation,<br>
with a native <b>deko3d</b> renderer based on <a href="https://github.com/masterspike52/reNut">reNut</a>: no CPU or GPU emulation.</p>

<p align=center><a href="https://dnds.carrd.co/"><img src="docs/support.svg" width="480" alt="Support the dev: dnds.carrd.co"></a></p>

> [!IMPORTANT]
> This is a fan project, not affiliated with or endorsed by Activision, Beenox, Marvel, Nintendo or Microsoft.
> **You need your own copy of the Xbox 360 game.** This repository holds no game files. The released NRO contains the
> game's translated program and shaders, but not the game's data: it does not run without your disc's files. Do not ask for
> game files.

## What it is

re_tasm2-nx runs the Xbox 360 version of The Amazing Spider-Man 2 (2014) natively on the Switch. It is not an emulator: the
game's PowerPC program was translated ahead of time into ARM64 code, so it runs as a regular homebrew program.
The first game has its own port: [re_tasm-nx](https://github.com/daitama/re_tasm-nx).

The graphics are native too. The renderer, based on [reNut](https://github.com/masterspike52/reNut), does not emulate
the Xbox 360's GPU: it takes the game's own Direct3D 9 calls and draws them with **deko3d**, the homebrew graphics API
made for the Switch's NVIDIA GPU, with no Vulkan or OpenGL layer in between. All 14,694 of the game's Xenos shaders, the
suit packs' included, were translated to GLSL ahead of time and are built into the NRO, which compiles them for the
Switch's GPU and keeps the result on the SD card. The 3D image can follow a dynamic resolution that adjusts to the GPU's
load, while the HUD and text stay sharp.

## Features

- **The whole game:** the story, the open city and the DLC suits, in English, French, German, Italian and Spanish.
- **Start menu:** checks your game files and DLC, and says what is missing or the wrong version.
- **Port menu in game:** hold **A+B+X+Y+L+R**. A small notice shows the buttons when the game starts.
- **Graphics profiles:** separate settings for handheld and docked, with Default, Xbox 360 and Custom presets.
- **Frame rate cap:** 30 fps for a steady pace (the default), or Off for the game's own pace as on the Xbox 360. It can be
  changed while you play, and a small FPS counter can be shown.
- **Controls:** button mapping, rumble, and Xbox or Nintendo button pictures. Every connected controller plays as
  player 1, so you can switch at any time.
- **Frame generation (optional):** a generated frame between each two of the game's own, for smoother motion, with
  shaders made from your own copy of Lossless Scaling (LSFG). It is off by default, and it adds some input delay.
- **Achievements:** the full list with icons, and a notice when one unlocks.
- **HOME Menu icon:** installed from the NRO itself.

## Performance

Tested on a retail Switch OLED at stock clocks, handheld:

- Interiors: about 30 fps.
- Open city: about 28-30 fps most of the time, with a 3D resolution between 540p and 720p. Busy moments dip for a short
  while, to 23 fps at the lowest in our last measured test. The detail distance is lowered automatically while frames
  are slow.
- For this pace the default settings leave out depth of field, motion blur and ambient occlusion, and thin the crowds and
  traffic to half. The port's menu brings each of them back.

## What you need

- A Switch that runs homebrew (Atmosphère).
- Your own Xbox 360 disc of the game (title ID 41560905), as an ISO or extracted (`Default.xex`, `Data`, `Video`, `nxeart`; about
  7 GB). On a FAT32 card, split an ISO into parts under 4 GB (`name.iso.0`, `name.iso.1`, ...). The port was made from one release of the disc, media ID
  65642734: the start menu refuses a `Default.xex` or an ISO of another one.
- Optional: the game's DLC packages, from your own console. The port knows three: Electro-Proof Suit,
  Ends of the Earth Suit and Web Threads Suit Pack.

No title update is needed.

## Installation

Put the port on the SD card with one of the two methods, then add your game's files.

### Web installer (recommended)

The [web installer](https://daitama.github.io/re_tasm2-nx-installer/) compiles most of the game's shaders on your PC ahead
of time, so the game stutters much less the first time you visit each area. It runs in your browser and uploads nothing.

1. Open the [web installer](https://daitama.github.io/re_tasm2-nx-installer/) in Chrome or Edge on a PC.
2. Choose your game: the disc image (`.iso`) or the folder it was extracted to, and any DLC, as packages or in a `.zip`. If
   the game's files are already on the SD card, untick the box instead.
3. Optional: add frame generation. Choose the `Lossless.dll` of your own copy of Lossless Scaling (the Windows app on
   Steam). It stays on your PC; only the shaders made from it go on the SD card.
4. Press **Create re_tasm2-nx.zip**. The page adds the port by itself, and takes about 15 to 30 minutes on a fast PC,
   longer on a slower one (it shows an estimate); leave the tab open. With the game's files the zip is about 7 GB.
5. Copy the zip's `switch/` folder to the root of the SD card. The NRO is in it.

### Manual

1. Download `re_tasm2-nx.nro` from the [releases page](https://github.com/daitama/re_tasm2-nx/releases).
2. Copy it to `sdmc:/switch/re_tasm2-nx/`.

Everything works the same (only frame generation needs the web installer, which makes its shaders), but the first visit to
each area can stutter while the console compiles new shaders. It keeps them, so this fades as you play.

### Game files and first start (both methods)

1. If the zip did not include them, copy your game's files beside the NRO:

   ```
   sdmc:/switch/re_tasm2-nx/re_tasm2-nx.nro
   sdmc:/switch/re_tasm2-nx/game_root/Default.xex    (or the .iso)
   sdmc:/switch/re_tasm2-nx/game_root/Data/
   sdmc:/switch/re_tasm2-nx/game_root/Video/
   sdmc:/switch/re_tasm2-nx/game_root/nxeart        (the menus' pictures)
   sdmc:/switch/re_tasm2-nx/dlc/                     (optional)
   ```

2. Open the NRO once from the Album and press **A** to install its HOME Menu icon. Sphaira's "Install Forwarder" works
   too.
3. Start the game from that icon. It cannot run from the Album, which does not give it enough memory.
4. When every required line is ticked, press **Start**.

Frame generation starts switched off: in the game, hold **A+B+X+Y+L+R** and set **Frame generation (LSFG)** to **30 x2**. If
the shaders are missing, the menu says so.

## Your files

All in `sdmc:/switch/re_tasm2-nx/`:

- `userdata/`: saves, profile and achievements. Back this up.
- `tasm2.toml`: settings. Delete it to restore the defaults.
- `deko3d_shaders.bin`, `pipeline_list.bin`: compiled shaders. Keep them when you update the NRO.
- `lsfg/`: the frame generation shaders, if you added them.

## Updating

Replace only `re_tasm2-nx.nro`, and keep the rest of the folder: your saves are in it. The HOME Menu icon stays as it is
unless a release says otherwise.

## Troubleshooting

- **Start is locked:** the start menu shows what is missing. For "not the supported version", see
  [What you need](#what-you-need).
- **Start asks for 4 CPU cores:** the game needs all four, and some forwarders give three. Start the game from its icon
  once, close it and open it again: the port then has written
  `sdmc:/atmosphere/contents/<the icon's ID>/exefs/main.npdm`, which gives that icon four. If it still asks, install the
  icon again from the Album, or with Sphaira and its CPU cores option at 4.
- **The menus have no pictures:** `nxeart` from your disc is missing in `game_root/`.
- **Reporting a problem:** open an [issue](https://github.com/daitama/re_tasm2-nx/issues) with what you were doing and the
  `sdmc:/switch/re_tasm2-nx/logs/` folder. If the icon does not install, add `forwarder_log.txt` and `applet_log.txt` from
  `sdmc:/switch/re_tasm2-nx/`. Never attach game files.

## Known issues

- Busy city streets can drop below 30 fps.
- A crash in the city, seen once in early testing and not since.

## How it works

- **The program:** the game's `default.xex` is translated function by function into C++ by the
  [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk)'s static recompiler, then compiled for the Switch with LTO and a
  profile of real play (PGO). The SDK's Switch layer stands in for the Xbox 360 kernel and system: files, threads,
  memory, audio (the game's Wwise engine, on its own core), input, saves, profiles and achievements.
- **The graphics:** a render thread turns the game's Direct3D 9 calls into draws, and a second thread on the fourth CPU
  core encodes them for deko3d. When a draw needs a shader variant that is not compiled yet, it is compiled in the
  background while the draw uses a general version of the same shader.
- **The game's data** (textures, models, sounds, videos) is not in the NRO: it is read from your disc's files, or straight
  from its ISO, at run time.

## Building from source

Windows, with LLVM clang and the Visual Studio Build Tools (CMake, Ninja), devkitPro (devkitA64, libnx, deko3d) and
Python 3 with `xxhash` and `Pillow`. The code generator and the shader tools read your own game, so nothing made from it
is in this repository (`app/generated`, `app/assets`, `out/` and `app/out/` are ignored).

1. Extract your disc (`tools/extract_iso.py`) and make `app/assets` point at the folder that holds `Default.xex` (a
   junction: `mklink /J app\assets <folder>`).
2. The host tools, once: `tools\build_host.bat` (the code generator), `tools\build_glslang.bat` (glslangValidator,
   for the renderer's EDRAM shaders) and `tools\deko3d_build_tools.bat <SPIRV-Cross source>` (a checkout of KhronosGroup/SPIRV-Cross; SPIRV-Cross and the
   PC uam, with devkitPro's MSYS2 clang).
3. `tools\build_pc.bat`: code generation (`app/renut_manifest.toml`), the post-codegen passes
   (`tools/post_codegen.py`), the shader dump (`out/renut_shader_dump`: the containers in the program and in the `.pkz`
   packages, `tools/renut_shader_dump.py` and `tools/pkz_shader_dump.py`) and the shader translation.
4. `powershell -File tools\switch_shaders.ps1`: the Switch shaders (GLSL for deko3d, `app/out/renut_switch`).
5. `tools\build_switch.bat`: the NRO, in `app/out/switch/`.

All of the game's own shaders are in the disc's files. The suit packs hold 59 more:
`tools/pkz_shader_dump.py --data <folder>` reads them from a folder with the packages' extracted files.

For the NRO to share, `tools\build_switch_release.bat` (`app/out/switch-pgo-use`, about half an hour): LTO, the PGO
profile in `pgo-inplace/` and the player's log files. The icon is `tools/switch/icon/tasm2_icon.jpg` when you have one, else
the project's plain icon.

The profile holds execution counts only, no game code. GCC ties it to the folder it was trained in, so the script builds
through a link named `tasm2-nx-rb766` beside this folder and takes the link away afterwards. A few SDK files have no counts
in this repository, because theirs are tied to the full path.

[docs/building.md](docs/building.md) describes the shared base in detail (it was written for the base's first game, so
its file names are that game's).

Nothing made from the game goes into this repository. The Nintendo button pictures are Kenney's.

## Credits

Built on the work of many projects; [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) lists them with their licenses. In
short: [reNut](https://github.com/masterspike52/reNut)'s renderer by masterspike52, the Switch ports and
[katamari-nx](https://github.com/ChanseyIsTheBest/katamari-nx) by ChanseyIsTheBest that this tree comes from,
masseffect-nx, nfsmw-nx and NFSMW Recompiled, the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) with parts of
[Xenia](https://xenia.jp), [XenosRecomp](https://github.com/hedge-dev/XenosRecomp), frame generation from
[blacklight_reswitch](https://github.com/lemasterxar5/blacklight_reswitch) and PalindromicBreadLoaf's lsfg-deko3d, and the
HOME Menu icon installer from [Cemu-nx](https://github.com/NaGaa95/Cemu-nx).

## License

GPL-3.0 ([LICENSE](LICENSE)) for `app/`, `tools/` and `docs/`; `sdk/` is BSD-3-Clause and `shaders/` MIT, as
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) explains.

The game's cover image (`docs/icon.jpg`) belongs to its owners and is not under these licenses.
