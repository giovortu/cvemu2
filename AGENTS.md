# CreatiVemu2 (`cvemu2`)

C++17 / SDL2 emulator for the VTech CreatiVision / Dick Smith Wizzard (6502 CPU @ 2 MHz, TMS9918/9929 VDP, 6821 PIA, SN76489 PSG).

## Repository Layout

- `src/`: Single source of truth for all emulator C++17 files and headers, built by Linux/Windows (`CMakeLists.txt`, `Makefile`, `Makefile.win`), Android (`android/app/jni/src/CMakeLists.txt`), and Web (`web/CMakeLists.txt`).
- `bin/`: Runtime assets (`bios/`, `roms/`, `assets/`) and default desktop CMake executable output (`bin/CreatiVemu2`).
- `android/`: Gradle / NDK Android project with `mobile` (`org.creativemu.cvemu2`) and `tv` (`org.creativemu.cvemu2.tv`, Leanback Android TV) product flavors under `android/app/src/{main,mobile,tv}/`.
- `web/`: Emscripten WebAssembly build config, frontend, screenshot generator, and `web/build.sh` (outputs self-contained bundle to `web/dist/`, git-ignored).
- `icons/`: Windows icon asset referenced by `CreatiVemu_private.rc`.

## Build and Verification

- **Desktop CMake (Linux, recommended)**: `cmake -B build && cmake --build build` (or `cmake --preset linux-release && cmake --build --preset linux-release`). Outputs `bin/CreatiVemu2`.
- **Desktop Make**: `make` outputs `bin/cvemu2`; Windows uses `CMakePresets.json` (`windows-vs2022` / `windows-release`) or `Makefile.win` (see [README.md](README.md)).
- **Android**: `cd android && ./gradlew assembleMobileDebug` (phone/tablet, `org.creativemu.cvemu2`, outputs `cvemu2-mobile-*.apk`) and `./gradlew assembleTvRelease` (Android TV / Leanback, `org.creativemu.cvemu2.tv`, outputs `cvemu2-tv-*.apk`, compiled with `-DCVEMU_ANDROID_TV=1`). Use JDK 17/21 (`JAVA_HOME=/usr/lib/jvm/java-21-openjdk-amd64`) with Gradle 8.7. Signed release APKs in repo root use `cvemu2-mobile-release.apk` and `cvemu2-tv-release.apk`. On Android, `SDL_HINT_TV_REMOTE_AS_JOYSTICK=0` and `SDL_HINT_ANDROID_TRAP_BACK_BUTTON=1` are set before `SDL_Init()` so TV remotes do not steal Player 1 from Bluetooth gamepads.
- **Web (Emscripten)**: `./web/build.sh` (auto-sources `~/emsdk/emsdk_env.sh`; supports `--homebrew-only`). Outputs `web/dist/` with SHA-256 `?v=<hash>` cache-busting stamped into `web/dist/index.html`.
- **Working directory requirement**: `BiosName` defaults to `"bios/Biosdsw.rom"` ([src/main.h](src/main.h)). Run desktop binaries from `bin/` (`cd bin && ./CreatiVemu2 roms/original/planetd.rom`) or pass an explicit BIOS path as the second argument.
- **Headless smoke test**: There is no built-in test suite. Check modified translation units with `g++ -std=c++17 -Wall -Wextra -Isrc -fsyntax-only src/<file>` and run:
  ```bash
  cd bin && SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 1 ./CreatiVemu2 roms/original/planetd.rom
  ```
  Exit code `124` (timeout) with no load error confirms clean initialization and main-loop execution.
- **Offline screenshot CLI (native only)**: `./CreatiVemu2 <rom> --screenshot <out.bmp> [--frames N]` saves `CvScreen` as an 8-bit BMP and exits `0`. `web/generate_screenshots.sh` runs this for every ROM in `bin/roms/` and converts each BMP to a lossless indexed PNG (`<stem>.png`) beside the ROM.

## Architecture and Memory Map

- **6502 Memory Map** ([src/cpu/cpu6502.cpp](src/cpu/cpu6502.cpp) `get6502memory` / `put6502memory`):
  - `0x0000-0x03FF`: 1 KB RAM, mirrored 4x across `0x0000-0x0FFF`.
  - `0x1000-0x1FFF`: 6821 PIA (`0x1000-0x1003` mirrored).
  - `0x2000-0x2FFF`: TMS9918 VDP read ports (`0x2000-0x2001`).
  - `0x3000-0x3FFF`: TMS9918 VDP write ports (`0x3000-0x3001`).
  - `0x4000-0xBFFF`: Cartridge ROM (`0x4000-0x7FFF` CS1, `0x8000-0xBFFF` CS0); CPU writes are ignored.
  - `0xC000-0xFFFF`: 2 KB BIOS (`0x0800`), mirrored 8x; BIOS boots from `0xFFFC` (`0xFF66`), reads VDP init table at `0xBFF0-0xBFF7`, copies `0xBFFC-0xBFFF` to `0x0200-0x0203`, and jumps via `0xBFFC` (typically `0xF808` -> `0xBFE8`).
- **ROM Loader** ([src/mem/cvmemory.cpp](src/mem/cvmemory.cpp)):
  - Supported ROM sizes: `4K` (`0x1000`), `6K` (`0x1800`), `8K` (`0x2000`), `10K` (`0x2800`), `12K` (`0x3000`), `16K` (`0x4000`), `18K` (`0x4800`), and `32K` (`0x8000`).
  - `hasValidCvHeader()` checks TMS9918 register masks and BIOS/cartridge vectors so swapped vs. linear bank orders (used by `6K`, `12K`, `16K`, and `18K` dumps) map their header to `0xBFE8-0xBFFF`.
  - `createCvMemory()` validates BIOS (`0x0800`) and ROM size before clearing `Memory`, so failed hot-loads preserve the running game.
- **Input Subsystems** (full 16-direction native CreatiVision switch matrix `kCvJoy16LowBits[16]` in [src/joystick/joystick.cpp](src/joystick/joystick.cpp) matching `Biosdsw.rom` `$FBB2..$FBC1`, plus `Fire 1=0x80` and `Fire 2=0x0c`; `createCvMemory()` auto-selects `JOYSTICK: 4-WAY` via `CvRom_NeedsFourWayJoystick()` for strict 4-way ROMs that reject exact 45-degree BIOS codes `3,7,11,15` (`planetd`, `deepsea`, `chopper`, `locomot`, `policej`, `airsea`) and `JOYSTICK: 16-WAY` for all other ROMs, with a manual Pause Menu override):
  - **Keyboard** ([src/keyboard/keyboard.cpp](src/keyboard/keyboard.cpp)): tracks held arrow keys and last pressed axis in `updateLeftJoyFromKeyboard()` (exact CreatiVision diagonal masks in 16-way mode; last-pressed cardinal in 4-way mode).
  - **USB / Bluetooth Gamepad** ([src/joystick/joystick.cpp](src/joystick/joystick.cpp)): `SDL_GameController` with `SDL_Joystick` fallback for up to 2 controllers (`LeftJoy`, `RightJoy`, swappable via `Gamepad_SwapPorts()`), native 16-way `CvJoy_DirFromVector()` (analog deadzone `8000`), `Gamepad_SetFourWayMode()` toggle, hot-plug enabled with `SDL_Log` device diagnostics. Maps `A`/`R1` to Fire 1 (`0x80`), `B`/`X`/`L1` to Fire 2 (`0x0c`), `Y` to CreatiVision key `B` (`LeftKeys &= 0xF9`), `R2` to `SPACE` (`RightJoy &= 0xF3`), and emits `GamepadAction` callbacks for `Start` (Menu), `Back`/`L2` (Virtual Keypad), and `L1+R1+Back` (Soft Reset NMI). Call `Gamepad_ReleaseAll()` before entering modal menus.
  - **Touch Controls** ([src/touch/touch_controls.cpp](src/touch/touch_controls.cpp)): 16-way touch joystick (`deadzone = max(2px, 5% radius)`, respects `Gamepad_IsFourWayMode()`), fire buttons, and toggleable L/R half-keyboards (enabled by default on Android mobile; permanently disabled when `CVEMU_ANDROID_TV` or `SDL_IsAndroidTV()` is active).
- **In-App Menu, ROM Browser, and Virtual Keypad** ([src/menu/menu.cpp](src/menu/menu.cpp)):
  - Unified `UiNavHelper` handles keyboard, Android TV remote (`SDLK_SELECT` = `DPAD_CENTER`, `SDLK_AC_BACK`, `SDLK_MENU`), `SDL_GameController` (D-Pad + analog stick with repeat + `L1`/`R1` paging), raw `SDL_Joystick`, and controller hot-plug forwarding across `LoadRom()`, `ShowMenu()`, and `ShowVirtualKeypad()`.
  - `LoadRom()` scans `bin/roms/` with subfolder navigation (`Enter`/`A`/`Right` enter folder, `[..]`/`Backspace`/`Left`/`B` go up, `PageUp`/`PageDown`/`L1`/`R1` scroll) and remembers the last visited subfolder.
  - `ShowMenu()` adapts its items to `IsAndroidTvMode()` (hiding touch-only entries on TV, exposing `VIRTUAL KEYPAD`, `SOFT RESET (NMI)`, `HARD RESET`, `PAD1: LEFT/RIGHT`, and `EXIT APP`).
  - `ShowVirtualKeypad()` provides a 4x10 gamepad-navigable CreatiVision keyboard matrix that queues 6-frame (~120 ms) key pulses stepped by `Menu_StepVirtualKeyPulse()` at VBlank.
- **Web / Emscripten Integration** ([src/main.cpp](src/main.cpp), `web/`):
  - Under `#ifdef __EMSCRIPTEN__`, uses `emscripten_set_main_loop` with a 50 Hz PAL accumulator (no `-sASYNCIFY`), starts with `audio_enabled = false`, exposes `cv_web_*` C bridge functions (`load_rom`, `reset`, `set_paused`, `is_paused`, `set_audio`, `set_volume`, `save_state`, `load_state`, `key`), and sets `SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT` to `#canvas`.
  - `SDL_CvPal` and `SDL_CvPalBw` in [src/main.h](src/main.h) use alpha `0xff` for correct RGBA8888 canvas blitting.
  - `web/app.js` uses `Module.locateFile` with `?v=<hash>` from `document.currentScript.src` for cache-busting behind CDNs such as Cloudflare.
- **Other Subsystems**: `src/video/tms9918.cpp`, `src/video/drv9918.cpp`, `src/pia/6821pia.cpp`, `src/audio/sn76496.cpp`, `src/savestate/savestate.cpp`, `src/font/font.cpp`.

## Conventions

- Keep `#ifdef WINDOWS`, `#ifdef __ANDROID__`, `#ifdef CVEMU_ANDROID_TV`, `#ifdef __EMSCRIPTEN__`, and POSIX code paths in sync when modifying filesystem or platform code (notably [src/menu/menu.cpp](src/menu/menu.cpp), [src/main.cpp](src/main.cpp), [src/touch/touch_controls.cpp](src/touch/touch_controls.cpp), and `android/app/src/{main,mobile,tv}/AndroidManifest.xml`).
- **Android warm-process re-entrancy**: `SDLActivity` finishes the Activity without killing the process, so `libmain.so` stays loaded across launches. Keep session globals reset at the top of `main()` and every SDL/font/VDP resource freed and nulled in `FreeEmu()` ([src/main.cpp](src/main.cpp)).
- When adding or removing a `.cpp` file in `src/`, update all 5 build files: `CMakeLists.txt`, `Makefile`, `Makefile.win`, `android/app/jni/src/CMakeLists.txt`, and `web/CMakeLists.txt`.
- Existing comments and user-facing log strings mix Italian and English; preserve existing comments unrelated to your changes.
