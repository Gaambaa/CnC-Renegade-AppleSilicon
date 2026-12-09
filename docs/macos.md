# Rebel on macOS (Apple Silicon)

This is an unofficial native port of Command & Conquer: Renegade to macOS on Apple Silicon. It is a
modified version of the game's source code, not the original program, and a work in progress. It
is not affiliated with or endorsed by Electronic Arts. You need your own copy of the game: this
repository contains no game data, and never will.

![Main menu](images/main-menu.jpg)

| | |
|---|---|
| ![Campaign, mission 1 cinematic](images/campaign-cinematic.jpg) | ![Campaign, mission 1](images/campaign-mission1.jpg) |
| ![Difficulty selection](images/difficulty.jpg) | ![Multiplayer practice on C&C_Field](images/practice-field.jpg) |

All screenshots are from the native arm64 build on an M1 Pro, at 1280x800, with the retail data
from the EA app.

## Status

Overall, roughly **70%** of the way to a complete Mac release. That figure is a judgement, weighted
by how much each area matters for playing the game:

| Area | Weight | Done | State |
|------|-------:|-----:|-------|
| Build and platform layer | 20 | 100% | The whole game builds for arm64 with clang; `ctest` passes. |
| Rendering | 15 | 95% | Direct3D 9 → DXVK → Vulkan → MoltenVK → Metal. No Retina rendering or gamma yet. |
| Menus and interface | 10 | 90% | Dialogs, text, mouse and keyboard work. Options pages are mostly untested. |
| Sound and music | 10 | 85% | 2D, 3D and streamed sound with WAV, ADPCM and MP3. No Doppler or EAX. |
| Window and input | 10 | 75% | Fullscreen, resizable window, mouse look and keyboard. Needs more play-testing; no gamepad. |
| Single-player campaign | 15 | 65% | Mission 1 plays, and saving and loading work. The other missions are untested. |
| Multiplayer | 10 | 50% | Practice games work. LAN is untested; the original online service is gone. |
| Movies (Bink) | 5 | 0% | Movies are skipped. |
| Packaging | 5 | 10% | Runs from the build directory. No `.app` bundle, signing or release build yet. |

## Requirements

- A Mac with Apple Silicon. Development is on macOS 27, and earlier versions have not been tested.
- Xcode command line tools (`xcode-select --install`).
- Homebrew packages: `sdl3`, `molten-vk`, `glslang`, `python@3.11` (or any Python 3).
- CMake 3.20 or later, Ninja and Meson. Homebrew works, or install them into a virtualenv with
  `pip install cmake ninja meson`.

## Building

### 1. DXVK

The renderer uses the same DXVK fork and commit as GeneralsX:

```sh
git clone https://github.com/generalsx-project/dxvk.git ../deps/dxvk
cd ../deps/dxvk
git checkout f66da559fd48cd55ddfebca38ed0f708c0f76a24
git submodule update --init --recursive
meson setup build-macos -Dbuildtype=release -Ddxvk_native_wsi=sdl3 \
  -Denable_d3d9=true -Denable_d3d8=false -Denable_d3d10=false -Denable_d3d11=false -Denable_dxgi=false
ninja -C build-macos
```

### 2. The game

```sh
cmake --preset macos-arm64 -DREBEL_DXVK_SOURCE_DIR=$PWD/../deps/dxvk
ninja -C build-macos
ctest --preset macos-arm64
```

The executable is `build-macos/bin/RenegadeD`. The build copies `libdxvk_d3d9.dylib` next to it.

CMake options:

- `REBEL_DXVK_SOURCE_DIR`: path to the DXVK checkout. If it is empty, CMake downloads the pinned commit
  for the headers, but you still have to build `libdxvk_d3d9.dylib` with Meson.
- `REBEL_AUDIO_BACKEND`: `sdl` (default) or `null` for a silent build.

## Installing the game files

You need your own copy of the PC game, updated to patch 1.037. The versions sold today on the EA app
and Steam (as part of *The Ultimate Collection*) already are. This repository does not include any
game files and does not explain how to get them.

The port needs only one folder from that installation: **`Data`**. It holds `always.dat`, the
campaign and multiplayer maps (`M01.mix`, `C&C_Field.mix`...) and the `Movies` folder. Nothing else
from the Windows installation is used. Executables, DLLs and launchers stay where they are.

1. Create a folder for the game, for example `~/Games/Renegade`.
2. Copy the `Data` folder from your installation into it, renamed to `data`:

   ```
   ~/Games/Renegade/
   └── data/
       ├── always.dat
       ├── always2.dat
       ├── M01.mix ... M13.mix
       ├── C&C_Field.mix ...
       └── Movies/
   ```

   On an APFS disk, `cp -cR <your installation>/Data ~/Games/Renegade/data` makes the copy without
   using extra space.
3. Check that `~/Games/Renegade/data/always.dat` exists. That is the file the game looks for first.

## Running

```sh
build-macos/bin/RenegadeD --game-dir ~/Games/Renegade
```

`--game-dir` is the folder that *contains* `data`, not `data` itself. You can set `REBEL_GAME_DIR`
instead.

- The game starts in fullscreen at your display's resolution. **Cmd+Enter** (or Alt+Enter)
  switches between fullscreen and a window. The window can be resized, and the picture scales to it.
- Saved games go to `data/SAVE` inside the game folder, as on Windows.
- Settings that Windows keeps in the registry are saved in
  `~/Library/Application Support/CnC_Rebel/registry.ini`. Delete that file to go back to the
  defaults.
- Intro and mission movies are skipped: Bink playback is not done yet.

### Troubleshooting

| Problem | Fix |
|---------|-----|
| "Cannot enter game folder" | The `--game-dir` path is wrong. It must be the folder that contains `data`. |
| Black screen or missing textures and text | `data` is incomplete or from an unpatched version. Copy `Data` again from an installation updated to 1.037. |
| The picture is too small or in the wrong place | Delete `registry.ini` (see above) so the game picks your display's resolution again. |
| The game crashes | macOS keeps a report in Console → Crash Reports (`RenegadeD-*.ips`). Open an issue and attach it. |

### Environment variables

| Variable | Effect |
|----------|--------|
| `REBEL_GAME_DIR` | Game folder, instead of `--game-dir`. |
| `REBEL_RESOLUTION=WxH` | Render resolution. The default is the display size. The game saves it. |
| `REBEL_WINDOWED=0/1` | Start in a window or fullscreen. The game saves it. |
| `REBEL_AUDIO=0` | No sound. |
| `REBEL_VULKAN_LIBRARY` | Path to the Vulkan driver or loader. The default is Homebrew's MoltenVK. |
| `REBEL_REGISTRY_FILE` | Use a different settings file. |
| `REBEL_KEEP_ACTIVE=1` | Keep running when the window loses focus. Useful for automated runs. |
| `REBEL_PRACTICE_MAP=<map>.mix` | Start a practice game on that map from the main menu. |
| `REBEL_SCREENSHOT=<frame>:<file.tga>` | Save that frame and log its draw count. Add `REBEL_SCREENSHOT_EXIT=1` to quit afterwards. |
| `REBEL_ASSERT_BREAK=1` | Asserts stop the game. By default they print a backtrace and continue. |
| `REBEL_AUTOCLICK="<frame>:<x>,<y>;<frame>:key=<name>;<frame>:text=<chars>"` | Click at game coordinates, tap a key (SDL key name) or type text, at those frames. Used to test menu flows unattended. |

`REBEL_SCREENSHOT` takes several captures: `REBEL_SCREENSHOT=300:a.tga,900:b.tga`. With
`REBEL_SCREENSHOT_EXIT=1` the game quits after the last one.

Automated runs use relative mouse mode while the game window is active. Moving the mouse during a
run moves the in-game cursor.

## How the port works

The game code is mostly unchanged. A platform layer provides what it expects from Windows, and the
renderer, audio and video SDKs are replaced. Everything specific to the port is under `Code/Platform`:

| Directory | Contents |
|-----------|----------|
| `compat/` | `rebel_compat.h`, force-included in every file: compiler differences, `\` paths in file names, small CRT helpers. |
| `win32shim/`, `win32shim*.cpp` | The Win32 subset the game uses: types, threads and synchronisation, windows and the message queue, GDI text through CoreText, COM/ATL stand-ins, and a registry of resources compiled into the game. |
| `sdl/` | `main()`: SDL3 windows, events turned into window messages and DirectInput state, mouse scaling, fullscreen. |
| `d3dx/` | The D3DX helpers the engine uses, on top of the d3d9 interfaces. |
| `miles/` | A Miles Sound System 6 replacement: an SDL3 mixer, a software 3D provider, and decoders (built-in WAV/ADPCM, AudioToolbox for MP3). |
| `resources/` | `rc_dialogs.py`: compiles the dialogs in `chat.rc` into DLGTEMPLATE data at build time. |
| `tests/`, `tools/` | A smoke test and a `.mix` inspection tool. |

Notes on some of the choices:

- **Direct3D 9 through DXVK.** DXVK's native build runs the existing renderer unchanged on Vulkan,
  and MoltenVK maps Vulkan to Metal. Outside Windows, Direct3D always renders windowed. Fullscreen is
  the window covering the desktop, with no display mode change, and DXVK scales the picture.
- **64-bit saved data.** Chunk files (maps, saves, definitions) store pointers, longs and wide strings
  in their 32-bit Windows layout. The helpers in `WWLib/chunkio.h` keep that layout. Pointers become
  32-bit IDs from one ID space shared with the save/load pointer remapper.
- **Settings** are kept in an ini file (`WWLib/registry_posix.cpp`), with the same keys and values as
  the Windows registry.

## Credits

- **Westwood Studios and Electronic Arts** made Command & Conquer: Renegade. In 2025 EA released its
  source code ([electronicarts/CnC_Renegade](https://github.com/electronicarts/CnC_Renegade)) under the
  GPL v3 with additional terms (see [LICENSE.md](../LICENSE.md)).
- **The CnC Rebel developers** ([winterheart/CnC_Rebel](https://github.com/winterheart/CnC_Rebel)) did
  the work this port starts from: the CMake build, the move to modern MSVC and Direct3D 9, and many
  fixes.
- **The GeneralsX project** ([generalsx-project](https://github.com/generalsx-project)) maintains the
  DXVK fork with the macOS fixes this port builds on. Its Generals/Zero Hour port showed the way.
- **[DXVK](https://github.com/doitsujin/dxvk)** by Philip Rebohle and contributors (zlib licence)
  translates Direct3D 9 to Vulkan.
- **[MoltenVK](https://github.com/KhronosGroup/MoltenVK)** by the Khronos Group (Apache 2.0) runs Vulkan
  on Metal.
- **[SDL](https://libsdl.org)** by Sam Lantinga and contributors (zlib licence) provides windows, input
  and audio output.
- Apple's AudioToolbox and CoreText frameworks are used for MP3 decoding and text.

## Not part of this repository

- Game data (`.mix`, `.dat`, `.BIK` files). It belongs to Electronic Arts.
- The RAD SDKs (Miles, Bink). The port does not use them.
