#!/bin/sh
# Downloads Lichess piece sets (SVG) and renders each piece to a 30x30 PNG.
# For every set it writes gfx/pieces_<set>.t3s; the Makefile packs each into
# romfs:/gfx/pieces_<set>.t3x (one small atlas per set, loaded on demand).
#
# Usage: tools/fetch_pieces.sh [set ...]
#   default: cburnett merida chessnut fantasy celtic spatial rhosgfx kiwen-suwi
# Env:   PIECE_SIZE (px, default 30 = one board square), LILA_REF (git ref, default master)
# Needs: curl, rsvg-convert (Debian/Ubuntu: apt install librsvg2-bin)
#
# Only sets whose licenses allow redistribution in this app are listed by default; see
# https://github.com/lichess-org/lila/blob/master/COPYING.md before adding others.
set -eu

SIZE="${PIECE_SIZE:-30}"
REF="${LILA_REF:-master}"
if [ "$#" -gt 0 ]; then SETS="$*"; else SETS="cburnett merida chessnut fantasy celtic spatial rhosgfx kiwen-suwi"; fi

cd "$(dirname "$0")/.."
mkdir -p gfx art/pieces

for SET in $SETS; do
    src="art/pieces_src/$SET"
    mkdir -p "$src" "gfx/pieces_$SET"
    ok=1
    for p in wP wN wB wR wQ wK bP bN bB bR bQ bK; do
        if ! curl -fsSL "https://raw.githubusercontent.com/lichess-org/lila/$REF/public/piece/$SET/$p.svg" -o "$src/$p.svg"; then
            echo "warning: $SET/$p.svg not found, skipping set $SET"; ok=0; break
        fi
        rsvg-convert -w "$SIZE" -h "$SIZE" "$src/$p.svg" -o "gfx/pieces_$SET/$p.png"
    done
    [ "$ok" = 1 ] || { rm -rf "gfx/pieces_$SET"; continue; }
    {
        echo "--atlas -f rgba8888 -z auto"
        for p in wP wN wB wR wQ wK bP bN bB bR bQ bK; do echo "pieces_$SET/$p.png"; done
    } > "gfx/pieces_$SET.t3s"
    echo "Rendered piece set '$SET' at ${SIZE}px"
done

# The app artwork (icon, splash, banner) is drawn with cburnett.
if [ -d art/pieces_src/cburnett ]; then cp art/pieces_src/cburnett/*.svg art/pieces/; fi
