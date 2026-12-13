# lichess3ds

An unofficial [Lichess](https://lichess.org) client for the Nintendo 3DS, written as homebrew in C
(libctru + citro2d, HTTPS through libcurl/mbedTLS). It uses the official
[Lichess Board API](https://lichess.org/api#tag/Board), so your normal Lichess account is fine.

## Features

- **Play online**: seek a rapid, classical or correspondence opponent in the lobby
- **Challenge a friend** by username (blitz allowed for direct challenges)
- **Play Stockfish**, levels 1-8
- **My games**: resume ongoing games, including correspondence
- **Incoming challenges**: accept or decline from anywhere (press X)
- Touch or D-pad moves, legal-move hints, promotion picker, clocks, SAN move list,
  draw offers, resign/abort, board flip, automatic reconnect

## Lichess rules for third-party clients

Lichess allows apps like this one only through the Board API, which is limited to **rapid, classical
and correspondence** games in the lobby. Blitz works only for direct challenges and games against
the AI. Bullet isn't possible. Engine help is forbidden, as on the website.

## Requirements

- A 3DS / 2DS / New 3DS with custom firmware (Luma3DS) and the Homebrew Launcher
- Wi-Fi
- A Lichess **personal API token** with these scopes:
  `board:play`, `challenge:read`, `challenge:write`.
  Create it at <https://lichess.org/account/oauth/token>.

## Install

**QR code (installs to the Home Menu):** in FBI, choose
Remote Install → Scan QR Code and scan:

![QR code for the latest lichess3ds.cia](https://github.com/voxain/lichess3ds/releases/latest/download/lichess3ds-qr.png)

It always points at the newest build:
`https://github.com/voxain/lichess3ds/releases/latest/download/lichess3ds.cia`

**Homebrew Launcher instead:** download `lichess3ds.3dsx` from the
[latest release](https://github.com/voxain/lichess3ds/releases/latest) and copy it to `SD:/3ds/`.

Then give the app your token. Either:

- create `SD:/3ds/lichess3ds/token.txt` containing just the token, or
- start the app and tap **Type token** (it saves the token to that file).

Then launch **Lichess 3DS** from the Home Menu, or from the Homebrew Launcher.

The token gives access to your account, so keep the SD card file private. You can revoke the token on
the Lichess website at any time.

## Controls

| Where | Input | Action |
|---|---|---|
| Menus | D-pad / touch, A, B | Navigate, select, back |
| Setup rows | Left / Right, or tap `<` `>` | Change value |
| Board | Tap piece, then target | Move |
| Board | D-pad + A | Move with the cursor |
| Board | B | Deselect |
| Board | SELECT / **Flip** | Flip board |
| Board | **Offer draw** / **Accept draw**, Y | Offer or accept a draw / decline an offer |
| Board | **Resign** (tap twice) | Resign, or abort before move 2 |
| Board | START / **Menu** | Back to menu (the game keeps running on Lichess) |
| Anywhere | X | Incoming challenges |

## Building

The GitHub Actions workflow builds on every push, so you don't need a local toolchain. Pushes to
`main` also package a `.cia` with makerom and replace the `latest-build` release.

To build locally, install [devkitPro](https://devkitpro.org/wiki/Getting_Started), then:

```sh
dkp-pacman -S 3ds-dev 3ds-curl 3ds-mbedtls 3ds-zlib
curl -o romfs/cacert.pem https://curl.se/ca/cacert.pem   # TLS root certificates
sh tools/fetch_pieces.sh cburnett                         # needs rsvg-convert (librsvg2-bin)
python3 tools/render_art.py                               # icon, splash, banner art
make
```

Host tests for the chess rules (perft) and JSON parser:

```sh
cc -O2 -Isource tests/test_host.c source/chess.c source/json.c -o test_host && ./test_host
```

## Layout

- `source/chess.c`: move generation, FEN/UCI/SAN (verified with standard perft positions)
- `source/json.c`: small JSON parser
- `source/net.c`: libcurl worker thread and NDJSON streams (one CPU core of their own on New 3DS)
- `source/main.c`: app state, Lichess API flows and the citro2d UI
- `gfx/pieces.t3s`, `tools/fetch_pieces.sh`: piece atlas definition and renderer

## Piece art

At build time, `tools/fetch_pieces.sh` downloads a piece set from the
[Lichess repository](https://github.com/lichess-org/lila/tree/master/public/piece) and renders each SVG
at exactly 30x30 px (one board square). `tex3ds` packs the 12 sprites into a single small texture atlas,
`romfs:/gfx/pieces.t3x`, that loads once at startup. If the atlas is missing, the app falls back to
lettered discs.

The default set is **cburnett** by Colin M.L. Burnett, licensed **GPLv2+**, so builds that include it
should be distributed under a GPL-compatible license. To switch sets, pass a different name to the
script (and the CI step). Sets with permissive licenses include `fantasy`, `spatial` and `celtic`
(MIT, Maurizio Monge) and `rhosgfx` (CC0). See Lichess's
[COPYING.md](https://github.com/lichess-org/lila/blob/master/COPYING.md) for every set's license.

## Artwork

The icon, splash screen and banner art in `art/*.svg` are composed from the same piece set and
rendered at build time by `tools/render_art.py`. The app writes a diagnostic log to
`SD:/3ds/lichess3ds/log.txt` on every launch (it never contains your token).

## Known limitations

- No Home Menu banner yet: the `.cia` has an icon, but the top screen stays blank when it's selected

- Standard chess only (no Chess960 or other variants)
- No chat input (incoming chat messages show briefly)
- No "claim victory" button when the opponent leaves

Not affiliated with Lichess.
