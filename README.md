# CreatiVemu2

C++17 / SDL2 emulator for the VTech CreatiVision / Dick Smith Wizzard (6502 CPU @ 2 MHz, TMS9918/9929 VDP, 6821 PIA, SN76489 PSG).

Builds from a single C++ source tree in `src/` for Linux, Windows, Android (Mobile & Android TV), and Web (WebAssembly via Emscripten).

## Repository Layout

- `src/`: Emulator C++17 source code and headers (`main.cpp`, `main.h`, `audio/`, `cpu/`, `font/`, `include/`, `joystick/`, `keyboard/`, `mem/`, `menu/`, `pia/`, `savestate/`, `touch/`, `video/`).
- `bin/`: Runtime assets (`bios/`, `roms/`, `assets/`) and default desktop CMake executable output (`bin/CreatiVemu2`).
- `android/`: Gradle / NDK project with vendored SDL2 and two `platform` flavors: `mobile` (`org.creativemu.cvemu2`) and `tv` (`org.creativemu.cvemu2.tv`, Android TV Leanback).
- `web/`: Emscripten CMake configuration, build script (`web/build.sh`), offline screenshot generator (`web/generate_screenshots.sh`), and static frontend (`index.html`, `style.css`, `app.js`). Build output goes to `web/dist/`.
- `icons/`: Application icon used by Windows resources (`CreatiVemu_private.rc`).

## Controls

### Keyboard and Gamepad

- **Joystick (auto 4-way / 16-way per ROM + manual override)**: Arrow keys or USB/Bluetooth gamepad automatically select `JOYSTICK: 4-WAY` for strict 4-way ROMs that discard exact 45-degree BIOS codes (`planetd.rom`, `deepsea.rom`, `chopper.rom`, `locomot.rom`, `policej.rom`, `airsea.rom` and their variants) and `JOYSTICK: 16-WAY` for 8-way/homebrew ROMs (`soccer.rom`, `tennis.rom`, `basic.rom`, `impetus32k.rom`, `ruptus.rom`, etc.), with a live manual override in the Pause Menu. On Android TV, the remote `DPAD_CENTER` button also maps to Fire 1 in-game while remaining Confirm in menus. A second connected controller maps to `RightJoy` (P1/P2 can be swapped from the in-app menu).
- **Fire 1**: `Left Ctrl` or Gamepad `A` / `R1`.
- **Fire 2**: `1` or Gamepad `B` / `X` / `L1`.
- **Gamepad Quick Keys**: `Y` sends CreatiVision key `B`, `R2` sends `SPACE`, `Start` (`Menu`) opens the in-app menu, `Back` (`Options` / `Select`) or `L2` opens the 4x10 Virtual CreatiVision Keypad, and `L1 + R1 + Back` triggers Soft Reset (NMI).
- **Start Game**: `V` (in the web frontend, also available via the `Start (V)` button).
- **CreatiVision Keyboard**: `A-Z`, `0-9`, `Shift`, `Backspace`, `Enter`, `Space`, `,`, `.`, `;`, `'`, `/`.

### Emulator Hotkeys (Desktop & Gamepad)

- `TAB` / Gamepad `Start`: Open/close in-app menu (ROM browser with folder navigation, virtual keypad, savestates, port swap, resets).
- `F2`: Pause / unpause.
- `F3`: Toggle fullscreen / windowed.
- `F5` / Gamepad `L1 + R1 + Back`: Reset (NMI).
- `ESC`: Quit (on Android / Android TV, `Back` opens the in-app menu instead of quitting directly).

## Build and Run

### Linux

#### 1. Install Dependencies

- **Ubuntu/Debian**:
  ```bash
  sudo apt-get update
  sudo apt-get install build-essential cmake pkg-config libsdl2-dev zlib1g-dev
  ```
- **Fedora**:
  ```bash
  sudo dnf groupinstall "Development Tools"
  sudo dnf install cmake pkgconf-pkg-config SDL2-devel zlib-devel
  ```
- **Arch Linux**:
  ```bash
  sudo pacman -S base-devel cmake pkgconf sdl2 zlib
  ```

#### 2. Build

Using CMake (recommended):
```bash
cmake --preset linux-release
cmake --build --preset linux-release
```
Or:
```bash
cmake -B build && cmake --build build
```
Outputs `bin/CreatiVemu2` alongside `bin/bios/` and `bin/roms/`.

Using Make:
```bash
make
```
Outputs `bin/cvemu2`. Optional system install: `sudo make install`.

#### 3. Run

`BiosName` defaults to `bios/Biosdsw.rom`, so run the binary from `bin/` (or pass an explicit BIOS path as the second argument):
```bash
cd bin
./CreatiVemu2 roms/original/planetd.rom
```

Omitting the ROM argument opens the built-in ROM selection menu.

#### Headless Screenshot Mode

Capture a single BMP frame from the VDP framebuffer without opening audio or waiting on frame pacing:
```bash
cd bin
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy ./CreatiVemu2 roms/original/planetd.rom --screenshot shot.bmp --frames 260
```

### Windows

#### Option A: CMake + Visual Studio 2022 + vcpkg (recommended)

Prerequisites: Visual Studio 2022 (`Desktop development with C++`), CMake 3.21+, Git.

```powershell
git clone https://github.com/microsoft/vcpkg "$env:USERPROFILE\vcpkg"
& "$env:USERPROFILE\vcpkg\bootstrap-vcpkg.bat" -disableMetrics
& "$env:USERPROFILE\vcpkg\vcpkg.exe" install --triplet x64-windows-static

cmake --preset windows-vs2022
cmake --build --preset windows-release
```

The manifest (`vcpkg.json`) installs `SDL2` and `zlib`. Run the binary from the output directory (`bin\CreatiVemu2.exe` or custom `CREATIVEMU_RUNTIME_DIR`).

#### Option B: MinGW (`Makefile.win`)

1. Install MinGW-w64 (`g++`, `mingw32-make`).
2. Extract the SDL2 MinGW development libraries (e.g. `C:/SDL2`).
3. Edit `SDL_PATH` in `Makefile.win` if needed.
4. Build:
   ```cmd
   mingw32-make -f Makefile.win
   ```
   Ensure `SDL2.dll` is next to `CvEmu2.exe` at runtime.

### Android (Mobile & Android TV)

Prerequisites: Android SDK + NDK `28.2.13676358`, JDK 17 or 21 compatible with Gradle 8.7. Configure `sdk.dir` in `android/local.properties` (git-ignored).

Two Gradle `platform` flavors are provided:
- **Mobile (`org.creativemu.cvemu2`)**: phone/tablet app with on-screen touch controls and gamepad support.
  ```bash
  cd android
  ./gradlew assembleMobileDebug
  adb install -r app/build/outputs/apk/mobile/debug/cvemu2-mobile-debug.apk
  ```
- **Android TV (`org.creativemu.cvemu2.tv`)**: dedicated Leanback package (`CreatiVemu2 TV`) with 320x180 TV banner, touch controls disabled, TV remote navigation (`SDL_HINT_TV_REMOTE_AS_JOYSTICK=0` so Bluetooth gamepads claim Player 1), controller-navigable ROM browser and pause menu, and a 4x10 gamepad virtual CreatiVision keypad.
  ```bash
  cd android
  ./gradlew assembleTvRelease
  # Sign with apksigner and install onto an Android TV / Google TV device:
  adb install -r cvemu2-tv-release.apk
  # Optional: push custom ROMs onto the TV device
  adb push mygame.rom /sdcard/Android/data/org.creativemu.cvemu2.tv/files/roms/
  ```

Bluetooth Gamepad / Google Stadia controls (Android TV & Mobile):
- **D-Pad / Left Stick**: 8-way CreatiVision joystick (and menu/ROM browser navigation)
- **A / R1**: Fire 1 (`0x80`) (Menu: Confirm / Open)
- **B / X / L1**: Fire 2 (`0x0C` / Key `1`) (Menu: `B` Back, `L1`/`R1` Page Up/Down in ROM browser)
- **Y**: Quick CreatiVision Key `B`
- **R2**: Quick CreatiVision Key `SPACE`
- **Menu (Start)**: Open / close in-game pause menu
- **Options (Back / Select) / L2**: Open / close 4x10 Gamepad Virtual CreatiVision Keypad (`L1 + R1 + Options` triggers Soft Reset NMI)

Builds native libraries for `arm64-v8a`, `armeabi-v7a`, and `x86_64` directly from `src/`.

### Web (WebAssembly / Emscripten)

Prerequisites: Emscripten SDK (`emsdk`), Python 3. `web/build.sh` automatically sources `~/emsdk/emsdk_env.sh` if `emcmake` is not in `PATH`.

```bash
# Install emsdk (no sudo required)
git clone https://github.com/emscripten-core/emsdk.git ~/emsdk
cd ~/emsdk && ./emsdk install latest && ./emsdk activate latest
cd -

# Optional: generate 256x192 PNG previews alongside each ROM in bin/roms/
# (requires native binary at bin/CreatiVemu2)
./web/generate_screenshots.sh

# Build self-contained web bundle into web/dist/
./web/build.sh                  # includes Original (18) + Homebrew (65) ROMs
./web/build.sh --homebrew-only  # includes only bin/roms/new/
```

`web/build.sh` copies the frontend (`index.html`, `style.css`, `app.js`), syncs ROMs and PNG previews into `web/dist/roms/`, generates `web/dist/roms.json` (ordered `Original` then `Homebrew`), compiles `cvemu2.js`, `cvemu2.wasm`, and `cvemu2.data` (preloading `bin/bios/`), and stamps a SHA-256 `?v=<hash>` cache-busting query string into `web/dist/index.html`.

Serve `web/dist/` over HTTP (browsers block WASM fetches over `file://`):
```bash
python3 -m http.server 8080 --directory web/dist
```
Then open `http://localhost:8080`.

Web features:
- Custom ROM picker dropdown with pixelated `64x48` previews grouped into `Original` and `Homebrew`.
- Local `.rom`/`.bin` file upload and drag-and-drop onto the canvas.
- Audio starts muted with a `Volume` slider (default `5%`).
- `Start (V)` button, `Reset (F5)`, `Pause (F2)`, `Fullscreen`, and `.sav` state download/upload.
- 50 Hz PAL fixed-timestep loop via `emscripten_set_main_loop` (no `-sASYNCIFY`).
