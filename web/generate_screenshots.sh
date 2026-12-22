#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
BIN_DIR="$REPO_ROOT/bin"
EMU_BIN="$BIN_DIR/CreatiVemu2"
FRAMES="${FRAMES:-260}"

if [ ! -x "$EMU_BIN" ]; then
    echo "Emulator binary not found at $EMU_BIN. Build first with: cmake -B build && cmake --build build" >&2
    exit 1
fi

python3 - "$BIN_DIR" "$EMU_BIN" "$FRAMES" <<'PY'
import os
import struct
import subprocess
import sys
import tempfile
import zlib

bin_dir = sys.argv[1]
emu_bin = sys.argv[2]
frames = int(sys.argv[3])
roms_dir = os.path.join(bin_dir, "roms")

def png_chunk(chunk_type, data):
    crc = zlib.crc32(chunk_type + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + chunk_type + data + struct.pack(">I", crc)

def bmp8_to_png(bmp_path, png_path):
    with open(bmp_path, "rb") as f:
        bmp = f.read()
    if bmp[:2] != b"BM":
        raise ValueError(f"Not a BMP file: {bmp_path}")
    bf_off_bits = struct.unpack_from("<I", bmp, 10)[0]
    bi_size = struct.unpack_from("<I", bmp, 14)[0]
    width, height_signed, planes, bpp, compression = struct.unpack_from("<iiHHI", bmp, 18)
    if planes != 1 or bpp != 8 or compression != 0:
        raise ValueError(f"Unsupported BMP format (planes={planes}, bpp={bpp}, compression={compression}) in {bmp_path}")
    clr_used = struct.unpack_from("<I", bmp, 46)[0]
    num_colors = clr_used if clr_used > 0 else 256
    pal_offset = 14 + bi_size
    plte = bytearray()
    for i in range(num_colors):
        b, g, r = bmp[pal_offset + i * 4 : pal_offset + i * 4 + 3]
        plte.extend((r, g, b))

    top_down = height_signed < 0
    height = abs(height_signed)
    row_stride = (width + 3) & ~3

    raw = bytearray()
    for y in range(height):
        src_y = y if top_down else (height - 1 - y)
        row_start = bf_off_bits + src_y * row_stride
        raw.append(0)  # PNG filter type 0 (None)
        raw.extend(bmp[row_start : row_start + width])

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0)
    png = bytearray(b"\x89PNG\r\n\x1a\n")
    png.extend(png_chunk(b"IHDR", ihdr))
    png.extend(png_chunk(b"PLTE", bytes(plte)))
    png.extend(png_chunk(b"IDAT", zlib.compress(bytes(raw), level=9)))
    png.extend(png_chunk(b"IEND", b""))

    with open(png_path, "wb") as f:
        f.write(png)

    # Return distinct pixel count for blank detection reporting
    return len(set(bmp[bf_off_bits : bf_off_bits + height * row_stride]))

rom_files = []
for root, dirs, files in os.walk(roms_dir):
    dirs.sort()
    for fname in sorted(files):
        if fname.lower().endswith((".rom", ".bin")):
            rom_files.append(os.path.join(root, fname))

env = os.environ.copy()
env["SDL_VIDEODRIVER"] = "dummy"
env["SDL_AUDIODRIVER"] = "dummy"

ok_count = 0
blank_roms = []
fail_roms = []

with tempfile.TemporaryDirectory() as tmpdir:
    tmp_bmp = os.path.join(tmpdir, "shot.bmp")
    for full_rom in rom_files:
        rel_rom = os.path.relpath(full_rom, bin_dir)
        out_png = os.path.splitext(full_rom)[0] + ".png"
        if os.path.exists(tmp_bmp):
            os.remove(tmp_bmp)
        proc = subprocess.run(
            [emu_bin, rel_rom, "--screenshot", tmp_bmp, "--frames", str(frames)],
            cwd=bin_dir,
            env=env,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            timeout=15,
        )
        if proc.returncode != 0 or not os.path.exists(tmp_bmp):
            fail_roms.append((rel_rom, proc.stderr.decode("utf-8", "replace").strip()))
            continue
        colors = bmp8_to_png(tmp_bmp, out_png)
        ok_count += 1
        if colors < 2:
            blank_roms.append(rel_rom)

print(f"Generated {ok_count}/{len(rom_files)} PNG screenshots.")
if blank_roms:
    print(f"Single-color (possibly blank) frames ({len(blank_roms)}): {', '.join(blank_roms)}")
if fail_roms:
    print(f"Failed ({len(fail_roms)}):")
    for r, err in fail_roms:
        print(f"  {r}: {err}")
    sys.exit(1)
PY
