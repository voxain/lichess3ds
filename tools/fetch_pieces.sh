#!/bin/sh
# Downloads a Lichess piece set (SVG) and renders each piece to a 30x30 PNG in gfx/.
# tex3ds then packs them into one small texture atlas (romfs/gfx/pieces.t3x).
#
# Usage: tools/fetch_pieces.sh [set]      (default: cburnett)
# Env:   PIECE_SIZE (px, default 30 = one board square), LILA_REF (git ref, default master)
# Needs: curl, rsvg-convert (Debian/Ubuntu: apt install librsvg2-bin)
#
# Check the set's license in https://github.com/lichess-org/lila/blob/master/COPYING.md
# before distributing builds. cburnett is GPLv2+.
set -eu

SET="${1:-${PIECE_SET:-cburnett}}"
SIZE="${PIECE_SIZE:-30}"
REF="${LILA_REF:-master}"

cd "$(dirname "$0")/.."
mkdir -p gfx art/pieces

# The SVGs stay in art/pieces/ so tools/render_art.py can use them for the icon, splash and banner.
for p in wP wN wB wR wQ wK bP bN bB bR bQ bK; do
    curl -fsSL "https://raw.githubusercontent.com/lichess-org/lila/$REF/public/piece/$SET/$p.svg" -o "art/pieces/$p.svg"
    rsvg-convert -w "$SIZE" -h "$SIZE" "art/pieces/$p.svg" -o "gfx/$p.png"
done

echo "Rendered piece set '$SET' at ${SIZE}px into gfx/"
