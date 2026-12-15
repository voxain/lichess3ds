# lichess3ds

An unofficial [Lichess](https://lichess.org) client for the Nintendo 3DS, written as homebrew in C
(libctru + citro2d, HTTPS through libcurl/mbedTLS). It uses the official
[Lichess Board API](https://lichess.org/api#tag/Board), so your normal Lichess account is fine.

## Features

- **Play online**: seek a rapid, classical or correspondence opponent in the lobby
- **Challenge a friend** by username (blitz allowed for direct challenges)
- **Play Stockfish**, levels 1-8, and **Again** to start another game with the same settings
- **Training**: offline games against Stockfish 11 running on the 3DS, levels 1-10, untimed or with a
  clock. Each coach feature has its own switch: move ratings (best ... blunder), eval bar, hints,
  "best was" arrows after mistakes, and takebacks
- **Game review**: after any finished game (Lichess or training), the 3DS analyses every move, marks
  inaccuracies, mistakes and blunders, gives each side an accuracy score (modelled on Lichess's), and
  shows the best continuation while you step through
- **Saved training games**: an unfinished training game is kept on the SD card; "Continue saved game"
  picks it up
- **Offline mode**: without a token or an internet connection, choose *Play offline*. Training,
  game review, the offline puzzle pack and settings all work; the online tiles are dimmed and connect
  (or ask for a token) when opened
- **Puzzles**: endless Lichess puzzles by theme (23 themes, 5 difficulties), an offline pack of a few
  thousand puzzles from the Lichess puzzle database built into the app, the Lichess and Chess.com
  daily puzzles and random Chess.com puzzles, with hints and the solution on demand. With
  Settings > Rated puzzles on, Lichess puzzle results count toward your Lichess puzzle rating
  (Chess.com's API is read-only, so those are always local)
- **My games**: resume ongoing games, including correspondence; the menu shows how many wait for you
- **Incoming challenges**: accept or decline from anywhere (press X)
- **Moves** by dragging pieces, tapping piece then square, or D-pad + A; smooth piece animation
- **Move history**: step back and forward through the game with L / R, jump back to the live position
  with Y; the move you're looking at is highlighted in the move list
- **Sounds** for moves, captures, checks, game start/end, low time and challenges (synthesized in-app)
- **Settings**: 8 piece sets, 13 board themes (6 of them dark), sound and volume, animation speed, move hints,
  coordinates, drag on/off, keep-awake during live games
- Clocks, captured pieces and material balance, draw offers, takebacks, resign/abort with confirmation,
  board flip, automatic reconnect
- **Safety nets**: leaving a live game, resigning, quitting and accepting a challenge mid-game all ask
  first; during live games the app keeps running with the lid closed (setting) so you don't drop out

## Engine and fair play

Training and review use Stockfish 11 on the device. Training games never touch Lichess, and review
only runs on games that have already finished, so neither breaks the Board API rule against engine
assistance. There is no engine help during live Lichess games.

Stockfish 11 is used rather than a newer version because newer releases rely on a neural network that
needs vector instructions the 3DS CPU doesn't have; the handcrafted evaluation of version 11 is far
faster there. The engine uses about 25 MB of memory (less on an Old 3DS) and starts only when you open
Training or Review.

## Lichess rules for third-party clients

Lichess allows apps like this one only through the Board API, which is limited to **rapid, classical
and correspondence** games in the lobby. Blitz works only for direct challenges and games against
the AI. Bullet isn't possible. Engine help is forbidden, as on the website.

## Requirements

- A 3DS / 2DS / New 3DS with custom firmware (Luma3DS)
- For online play: Wi-Fi and a Lichess **personal API token** (training and offline puzzles need
  neither) with these scopes:
  `board:play`, `challenge:read`, `challenge:write`
  (add `puzzle:read` and `puzzle:write` if you want rated puzzles).
  Create it at <https://lichess.org/account/oauth/token>.
- For sound: `SD:/3ds/dspfirm.cdc`, created once by running the DSP1 homebrew (most CFW setups have it)

## Install

**QR code (installs to the Home Menu):** in FBI, choose
Remote Install → Scan QR Code and scan:

![QR code for the latest lichess3ds.cia](https://github.com/voxain/lichess3ds/releases/latest/download/lichess3ds-qr.png)

It always points at the newest build:
`https://github.com/voxain/lichess3ds/releases/latest/download/lichess3ds.cia`.
Scanning it again later updates the app in place; your token and settings stay on the SD card.

**Homebrew Launcher instead:** download `lichess3ds.3dsx` from the
[latest release](https://github.com/voxain/lichess3ds/releases/latest) and copy it to `SD:/3ds/`.

Then give the app your token. Either:

- create `SD:/3ds/lichess3ds/token.txt` containing just the token, or
- start the app and tap **Type token** (it saves the token to that file).

The token gives access to your account, so keep the SD card file private. You can revoke the token on
the Lichess website at any time.

## Controls

| Where | Input | Action |
|---|---|---|
| Menus | D-pad / touch, A, B | Navigate, select, back |
| Option rows | Left / Right, or tap `<` `>` | Change value |
| Board | Drag a piece, or tap piece then square | Move |
| Board | D-pad + A | Move with the cursor |
| Board | L / R (hold to repeat), or the ◀ ▶ buttons | Step back / forward through the moves |
| Board | Y, tap the board, or the ▶▶ button | Return to the current position |
| Board | Y (when offered) | Decline a draw offer or takeback request |
| Board | Undo button | Ask for a takeback, or accept your opponent's request |
| Board | B | Deselect |
| Board | SELECT / flip button | Flip the board |
| Board | ½ button | Offer or accept a draw |
| Board | **Resign** / **Abort** | Resign, or abort before move 2 (asks first) |
| Board | START / **Menu** | Back to the menu (asks first during a live game) |
| Training | Bulb / Undo buttons | Hint (piece, then full move) / take back |
| Puzzle | Bulb / eye / Retry buttons | Hint / show the solution / start over |
| After a game | Review button | Analyse the game with Stockfish |
| Anywhere | X | Incoming challenges |

## Files on the SD card

`SD:/3ds/lichess3ds/` holds `token.txt`, `settings.ini` and `log.txt`. The log is rewritten on every
launch and records startup, network timings and errors, never the token. It's the first thing to look
at when something goes wrong; each release also includes `lichess3ds-debug.elf` for mapping crash
addresses to code.

## Building

The GitHub Actions workflow builds on every push, so you don't need a local toolchain. Pushes to
`main` also package a `.cia` with makerom and replace the `latest-build` release.

To build locally, install [devkitPro](https://devkitpro.org/wiki/Getting_Started), then:

```sh
dkp-pacman -S 3ds-dev 3ds-curl 3ds-mbedtls 3ds-zlib
curl -o romfs/cacert.pem https://curl.se/ca/cacert.pem   # TLS root certificates
sh tools/fetch_pieces.sh                                  # piece sets; needs rsvg-convert (librsvg2-bin)
python3 tools/render_art.py                               # icon, splash, banner art
make            # .3dsx
make cia        # .cia (needs makerom)
```

Host tests for the chess rules (perft) and JSON parser:

```sh
cc -O2 -Isource tests/test_host.c source/chess.c source/json.c -o test_host && ./test_host
```

## Layout

- `source/main.c`: app state, Lichess API flows and screens
- `source/ui.c`: drawing kit (cards, buttons, text, hint bars)
- `source/net.c`: libcurl worker thread, NDJSON streams, TLS session sharing and keep-alive
- `source/sound.c`: NDSP playback of sounds synthesized at startup
- `source/settings.c`: `settings.ini`
- `source/chess.c`: move generation, FEN/UCI/SAN/PGN (verified with standard perft positions)
- `engine/stockfish/`: Stockfish 11 (GPLv3) with a small, marked 3DS port layer (`port3ds.h`)
- `engine/engine_core.cpp`, `engine/engine.c`: C wrapper and background worker for the engine
- `source/json.c`: small JSON parser
- `tools/fetch_pieces.sh`, `tools/render_art.py`, `art/*.svg`: build-time artwork

## Piece sets and artwork

The offline puzzle pack is built at compile time from the
[Lichess puzzle database](https://database.lichess.org/#puzzles) (CC0) by `tools/make_puzzle_pack.py`.

`tools/fetch_pieces.sh` downloads piece sets from the
[Lichess repository](https://github.com/lichess-org/lila/tree/master/public/piece) and renders each
piece at exactly 30x30 px (one board square). Every set becomes one small texture atlas,
`romfs:/gfx/pieces_<set>.t3x`, and only the selected set is loaded.

| Set | Author | License |
|---|---|---|
| cburnett (default) | Colin M.L. Burnett | GPLv2+ |
| merida | Armando Hernandez Marroquin | GPLv2+ |
| chessnut | Alexis Luengas | Apache 2.0 |
| fantasy, celtic, spatial | Maurizio Monge | MIT |
| rhosgfx | RhosGFX | CC0 1.0 |
| kiwen-suwi | neverRare | CC BY 4.0 |

Because cburnett and merida are GPLv2+, builds that include them should be distributed under a
GPL-compatible license. Licenses for every Lichess set are in
[COPYING.md](https://github.com/lichess-org/lila/blob/master/COPYING.md); sets marked non-commercial
(CC BY-NC-SA) are deliberately not included.

The icon, splash screen and banner art in `art/*.svg` are composed from the cburnett pieces and
rendered by `tools/render_art.py`. All sounds are synthesized in `source/sound.c`.

The Home Menu banner (`.bnr`) is built by `tools/make_banner.py`, an independent Python implementation
of the CBMD/CGFX/CWAV formats. Its fixed CGFX model header (`tools/banner/cgfx_header.bin`) comes from
bannertool by Steveice10, MIT licensed (`tools/banner/LICENSE-bannertool.txt`).

## Latency

Each move is an HTTPS request. Opening a new TLS connection costs about a second on 3DS hardware, so
the app keeps its request connection warm during live games (a light request after 25 s of idle
time), shares TLS sessions between connections so new ones can resume instead of doing a full
handshake, and caches DNS. `log.txt` records the time of every request and whether it reused a
connection.

## Known limitations

- Standard chess only (no Chess960 or other variants)
- No chat input (incoming chat messages show briefly)
- No premoves, and no "claim victory" button when the opponent leaves

## License

GPL-3.0 (see `LICENSE`), as required by Stockfish and the cburnett/merida piece sets.
Stockfish is by the Stockfish developers (see `engine/stockfish/AUTHORS`).

Not affiliated with Lichess or Chess.com.
