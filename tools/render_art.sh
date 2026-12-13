#!/bin/sh
# Renders the app artwork from art/*.svg (run tools/fetch_pieces.sh first; the art uses its piece SVGs).
#   icon.png        48x48   Home Menu / Homebrew Launcher icon (picked up by the Makefile)
#   gfx/splash.png  400x240 top-screen splash, packed into romfs:/gfx/splash.t3x
#   cia/banner.png  256x128 Home Menu banner for the .cia (bannertool)
# Needs: rsvg-convert (Debian/Ubuntu: apt install librsvg2-bin)
set -eu
cd "$(dirname "$0")/.."
test -f art/pieces/wN.svg || { echo "art/pieces/ missing - run tools/fetch_pieces.sh first"; exit 1; }
mkdir -p gfx cia
rsvg-convert -w 48 -h 48 art/icon.svg -o icon.png
rsvg-convert -w 400 -h 240 art/splash.svg -o gfx/splash.png
rsvg-convert -w 256 -h 128 art/banner.svg -o cia/banner.png
echo "Rendered icon.png, gfx/splash.png, cia/banner.png"
