# Major changes for CnC: Rebel

## Unreleased - macOS port

Work in progress: a native build for macOS on Apple Silicon. See [docs/macos.md](docs/macos.md).

* Win32 compatibility layer for POSIX (`Code/Platform`).
* Direct3D 9 through DXVK, Vulkan and MoltenVK, with a D3DX subset.
* SDL3 windows and input, with desktop fullscreen and mouse scaling.
* Miles Sound System replacement on SDL3, using AudioToolbox to decode MP3.
* Dialog resources compiled from `chat.rc` at build time.
* Chunk files (maps, saves) keep their 32-bit layout on 64-bit builds.
* Settings are kept in an ini file instead of the registry.
* Fix: the game clock started from the Mac's uptime, so every click counted as a double click and
  Single Player could not be opened.
* Fix: crash when reading the WAV header of a streamed sound (menu clicks, purchases, announcements).
* Fix: vehicle seat lists in saved data on 64-bit builds.
* Fix: saved games. The save and config folders were created next to the executable, with
  backslashes in their names, instead of in the game folder.
* Fix: the load and save screens showed file times in UTC instead of local time.
* `Renegade.app`: release preset for macOS 14 and later, and `scripts/package-macos.sh`, which bundles
  SDL3, MoltenVK and DXVK. The app finds the game folder by itself or asks for it once.
* Fix: a deadlock when the menu music stopped while it was still being decoded (new campaign in
  optimised builds).
* Fix: optimised builds with debug messages could not find the mission scripts library.
* Fix: the default CMake module list on macOS did not include the game.
* Fix: the mouse. The Mac pointer stayed visible and out of step with the game's cursor, and mouse
  look stopped at the window edges. The game now captures the mouse while active, like the
  original's exclusive DirectInput mouse.
* Class objects passed to `...` (clang compiles them into a trap) are now a build error; the five
  that existed are fixed.

## 1.34.2 - TECHNICIAN

This release aimed to be intermediate stable base for new features and enhancements. Codebase migrated to recent
Platform SDK and now game requires at least Windows 10.

* Project migrated to MSVC 2022 and Windows Platform SDK 10 with cmake as main buildsystem.
* Project migrated to support C++20 standard.
* Project now uses dxsdk-d3dx package from vcpkg, all required DirectX dependencies are bundled into release tarball.
* Remove and replace some deprecated D3DX aux libraries (dxerr and d3dxmath).
* LevelEdit now uses same registry location `HKEY_CURRENT_USER\Software\CnC_Rebel\Rebel` as game.
* Properly identify build info in main screen and logs (include version, codename and build hash to messages).
* Fixes some compilation warnings.
* Fixes some runtime errors and compatibility issues.

## 1.034.1 - MIRAGE TANK

This is the last build that supports Windows XP. Next releases will require a more recent platform.

* Built with MSVC 2010.
* Migrated to DirectX 9.0 SDK June 2010. Game now requires DirectX End-User Runtimes (June 2010).
* Fix runtime error on starting Campaign.
* Migrate all registry keys from `HKEY_LOCAL_MACHINE\Software\Westwood\Renegade` to `HKEY_CURRENT_USER\Software\CnC_Rebel\Rebel`.
  Game and WWConfig will migrate old entries to new locations automatically.
* Minor fixes and enhancements to code.

## 1.034.0 - MINIGUNNER

* Built with MSVC 6.0.
* Linked with DirectX 9.0 in compat mode.
* Fixed version generation in main screen.
* Runnable Level Editor.
* GameSpy code (mainly query and reporting stuff) are disabled with ENABLE_GAMESPY macro.
* Imported GNU Regex from Gnulib circa 2002.
