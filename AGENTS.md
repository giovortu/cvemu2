# CreatiVemu2 (`cvemu2`)

C++17 / SDL2 emulator for the VTech CreatiVision / Dick Smith Wizzard (6502 CPU @ 2 MHz, TMS9918/9929 VDP, 6821 PIA, SN76489 PSG).

## Build & Run

- **Build (CMake, recommended)**: `cmake --build build` (or `cmake --preset linux-release && cmake --build --preset linux-release`). Outputs `bin/CreatiVemu2` directly into `bin/`.
- **Build (Make)**: `make` outputs `bin/cvemu2`; Windows uses `Makefile.win` or CMake preset `windows-vs2022` (see [BUILD.MD](BUILD.MD)).
- **Working directory requirement**: `BiosName` defaults to `"bios/Biosdsw.rom"` ([main.h](main.h)). Run the binary from `bin/` (`cd bin && ./CreatiVemu2 roms/<file>.rom`) or pass an explicit BIOS path as the second argument.
- **Headless smoke test**: There is no built-in test suite. Verify changes by building cleanly, checking modified translation units with `g++ -std=c++17 -Wall -Wextra -I. -fsyntax-only <file>`, and running:
  ```bash
  cd bin && SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 1 ./CreatiVemu2 roms/awass.rom
  ```
  Exit code `124` (timeout) with no load error confirms clean initialization and main-loop execution.

## Architecture & Memory Map

- **6502 Memory Map** ([cpu/cpu6502.cpp](cpu/cpu6502.cpp) `get6502memory` / `put6502memory`):
  - `0x0000–0x03FF`: 1 KB RAM, mirrored 4× across `0x0000–0x0FFF`.
  - `0x1000–0x1FFF`: 6821 PIA (`0x1000–0x1003` mirrored).
  - `0x2000–0x2FFF`: TMS9918 VDP read ports (`0x2000–0x2001`).
  - `0x3000–0x3FFF`: TMS9918 VDP write ports (`0x3000–0x3001`).
  - `0x4000–0xBFFF`: Cartridge ROM (`0x4000–0x7FFF` CS1, `0x8000–0xBFFF` CS0); CPU writes are ignored.
  - `0xC000–0xFFFF`: 2 KB BIOS (`0x0800`), mirrored 8×; BIOS boots from `0xFFFC` (`0xFF66`), reads VDP init table at `0xBFF0–0xBFF7`, copies `0xBFFC–0xBFFF` to `0x0200–0x0203`, and jumps via `0xBFFC` (typically `0xF808` → `0xBFE8`).
- **ROM Loader** ([mem/cvmemory.cpp](mem/cvmemory.cpp)):
  - Supported ROM sizes: `4K` (`0x1000`), `6K` (`0x1800`), `8K` (`0x2000`), `10K` (`0x2800`), `12K` (`0x3000`), `16K` (`0x4000`), `18K` (`0x4800`), and `32K` (`0x8000`).
  - `hasValidCvHeader()` checks TMS9918 register masks and BIOS/cartridge vectors so swapped vs. linear bank orders (used by `6K`, `12K`, `16K`, and `18K` dumps) map their header to `0xBFE8–0xBFFF`.
  - `createCvMemory()` validates BIOS (`0x0800`) and ROM size before clearing `Memory`, so failed hot-loads from the menu preserve the running game.
- **In-App Menu & ROM Browser** ([menu/menu.cpp](menu/menu.cpp)):
  - `LoadRom()` scans `bin/roms/` with subfolder navigation (`Enter`/`Right` enter folder, `[..]`/`Backspace`/`Left` go up, `PageUp`/`PageDown` scroll) and remembers the last visited subfolder.
- **Other Subsystems**: `main.cpp` (SDL2 loop, CLI, audio/frame pacing), `video/tms9918.cpp` & `video/drv9918.cpp`, `pia/6821pia.cpp`, `audio/sn76496.cpp`, `keyboard/keyboard.cpp`, `savestate/savestate.cpp`, `font/font.cpp`.

## Conventions

- Keep `#ifdef WINDOWS` and POSIX code paths in sync when modifying filesystem or platform code (notably [menu/menu.cpp](menu/menu.cpp) and [CMakeLists.txt](CMakeLists.txt)).
- Existing comments and user-facing log strings mix Italian and English; preserve existing comments unrelated to your changes.
