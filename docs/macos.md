# Rebel on macOS (Apple Silicon)

This is an unofficial native port of Command & Conquer: Renegade to macOS on Apple Silicon. It is a
work in progress. It is not affiliated with or endorsed by Electronic Arts. You need your own copy
of the game: this repository contains no game data, and never will.

## Status

| Area | State |
|------|-------|
| Build (arm64, clang, CMake + Ninja) | Works. The whole game links; `ctest` passes. |
| Rendering | Works. Direct3D 9 → DXVK → Vulkan → MoltenVK → Metal. |
| Menus, dialogs, text | Works. Dialogs come from `chat.rc`; text is drawn with CoreText. |
| Practice and multiplayer maps | Work. Tested on `C&C_Field` with the retail data. |
| Single-player campaign | The data loads; the missions have not been played through yet. |
| Sound and music | Works (SDL3 output; WAV, IMA ADPCM and MP3 decoding). |
| Display | Fullscreen at the display size by default; resizable window; Cmd+Enter toggles. |
| Movies (Bink) | Not yet: movies are skipped. |
| In-game controls | Implemented (keyboard, mouse look); still being tested. |
| Online multiplayer | No. The original servers are gone; LAN is untested. |
| `.app` bundle | Not yet. The game runs from the build directory. |
| iPhone / iPad | Planned. |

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

## Game data

The port needs the data from the Windows version, fully patched to 1.037: the `Data` folder
containing `always.dat` and the `.mix` files. Both stores below sell that version:

- **EA app:** the Mac EA app only installs Mac games. Install the Windows EA app in a CrossOver bottle
  and download Renegade there. The game does not need to run in CrossOver. The files end up in
  `~/Library/Application Support/CrossOver/Bottles/<bottle>/drive_c/Program Files/EA Games/Renegade/`.
- **Steam** ([app 2229890](https://store.steampowered.com/app/2229890/)): download the Windows depot with
  `steamcmd +@sSteamCmdForcePlatformType windows +login <user> +app_update 2229890 +quit`.

Copy the `Data` folder to a directory of your own as `data`. On APFS, `cp -cR` makes the copy without
using extra disk space:

```sh
mkdir -p ~/Games/Renegade
cp -cR ".../EA Games/Renegade/Data" ~/Games/Renegade/data
```

## Running

```sh
build-macos/bin/RenegadeD --game-dir ~/Games/Renegade
```

- **Cmd+Enter** (or Alt+Enter) switches between fullscreen and a window. The window can be resized,
  and the picture scales to it.
- Settings that Windows keeps in the registry are saved in
  `~/Library/Application Support/CnC_Rebel/registry.ini`.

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

## Not part of this repository

- Game data (`.mix`, `.dat`, `.BIK` files). It belongs to Electronic Arts.
- The RAD SDKs (Miles, Bink). The port does not use them.
