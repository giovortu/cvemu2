#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
DIST_DIR="$SCRIPT_DIR/dist"

HOMEBREW_ONLY=0
for arg in "$@"; do
    case "$arg" in
        --homebrew-only)
            HOMEBREW_ONLY=1
            ;;
        *)
            echo "Usage: $0 [--homebrew-only]" >&2
            exit 1
            ;;
    esac
done

# Prepare clean self-contained dist directory
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR"

# Copy static frontend files
cp "$SCRIPT_DIR/index.html" "$SCRIPT_DIR/style.css" "$SCRIPT_DIR/app.js" "$DIST_DIR/"

# Sync ROMs from bin/roms into web/dist/roms and generate web/dist/roms.json
if [ "$HOMEBREW_ONLY" -eq 1 ]; then
    mkdir -p "$DIST_DIR/roms"
    cp -R "$REPO_ROOT/bin/roms/new" "$DIST_DIR/roms/new"
else
    cp -R "$REPO_ROOT/bin/roms" "$DIST_DIR/roms"
fi

python3 - "$DIST_DIR/roms" "$DIST_DIR/roms.json" <<'PY'
import json
import os
import sys

roms_dir = sys.argv[1]
out_path = sys.argv[2]

entries = []
for root, dirs, files in os.walk(roms_dir):
    dirs.sort()
    for fname in sorted(files):
        if not fname.lower().endswith((".rom", ".bin")):
            continue
        full = os.path.join(root, fname)
        rel = os.path.relpath(full, roms_dir).replace(os.sep, "/")
        parts = rel.split("/")
        if parts[0] == "new":
            group = "Homebrew"
        elif parts[0] == "original":
            group = "Original"
        else:
            group = parts[0].capitalize() if len(parts) > 1 else "Other"
        entry = {
            "group": group,
            "name": fname,
            "path": "roms/" + rel,
        }
        preview_rel = os.path.splitext(rel)[0] + ".png"
        if os.path.exists(os.path.join(roms_dir, preview_rel)):
            entry["preview"] = "roms/" + preview_rel
        entries.append(entry)

group_order = {"Original": 0, "Homebrew": 1}
entries.sort(key=lambda e: (group_order.get(e["group"], 2), e["group"].lower(), e["name"].lower()))

with open(out_path, "w", encoding="utf-8") as f:
    json.dump(entries, f, indent=2)
    f.write("\n")

print(f"Generated {out_path} with {len(entries)} ROMs.")
PY

if ! command -v emcmake >/dev/null 2>&1 && [ -f "$HOME/emsdk/emsdk_env.sh" ]; then
    # shellcheck disable=SC1091
    source "$HOME/emsdk/emsdk_env.sh" >/dev/null 2>&1
fi

if ! command -v emcmake >/dev/null 2>&1; then
    echo "Emscripten (emcmake) not found. Install emsdk in ~/emsdk or run: source ~/emsdk/emsdk_env.sh" >&2
    exit 1
fi

emcmake cmake -S "$SCRIPT_DIR" -B "$SCRIPT_DIR/build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$SCRIPT_DIR/build"

# Stamp content-hash cache-busting query string into dist/index.html
python3 - "$DIST_DIR" <<'PY'
import hashlib
import os
import sys

dist_dir = sys.argv[1]
h = hashlib.sha256()
for fname in ("style.css", "app.js", "cvemu2.js", "cvemu2.wasm", "cvemu2.data", "roms.json"):
    with open(os.path.join(dist_dir, fname), "rb") as f:
        h.update(f.read())
ver = h.hexdigest()[:10]

index_path = os.path.join(dist_dir, "index.html")
with open(index_path, "r", encoding="utf-8") as f:
    html = f.read()

html = html.replace('href="style.css"', f'href="style.css?v={ver}"')
html = html.replace('src="app.js"', f'src="app.js?v={ver}"')
html = html.replace('src="cvemu2.js"', f'src="cvemu2.js?v={ver}"')

with open(index_path, "w", encoding="utf-8") as f:
    f.write(html)

print(f"Stamped cache-busting version: ?v={ver}")
PY

echo "Web build complete in: $DIST_DIR"
echo "Serve locally with: python3 -m http.server 8080 --directory web/dist"
