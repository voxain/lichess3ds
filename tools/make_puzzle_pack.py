#!/usr/bin/env python3
"""Build the offline puzzle pack from (part of) the Lichess puzzle database (CC0).

Usage: zstd -dc lichess_db_puzzle.csv.zst | head -n N | make_puzzle_pack.py out.dat [per_bucket]

Input columns: PuzzleId,FEN,Moves,Rating,RatingDeviation,Popularity,NbPlays,Themes,GameUrl,OpeningTags
Output: one puzzle per line, "id|rating|themebits(hex)|fen|moves", where theme bit i matches
PZ_THEMES[i] in source/main.c (bit 0, "mix", is unused). Moves are UCI; the first is the
opponent's move that sets up the puzzle, exactly as in the database.

Puzzles are picked so every theme has up to `per_bucket` puzzles in each of the five rating
bands the app uses for difficulty, preferring well-tested, popular puzzles.
"""
import csv
import sys

THEMES = ["mix", "mateIn1", "mateIn2", "mateIn3", "fork", "pin", "skewer", "discoveredAttack",
          "hangingPiece", "sacrifice", "deflection", "attraction", "backRankMate", "promotion",
          "defensiveMove", "quietMove", "opening", "middlegame", "endgame", "rookEndgame",
          "pawnEndgame", "short", "long"]
BIT = {t: i for i, t in enumerate(THEMES)}
BANDS = [1050, 1350, 1650, 1950]  # band edges; the app aims at 900/1200/1500/1800/2100


def band(rating):
    for i, edge in enumerate(BANDS):
        if rating < edge:
            return i
    return len(BANDS)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    out = sys.argv[1]
    per_bucket = int(sys.argv[2]) if len(sys.argv) > 2 else 40
    counts = {}
    picked = []
    seen = 0
    reader = csv.reader(sys.stdin)
    for row in reader:
        if len(row) < 8 or row[0] == "PuzzleId":
            continue
        seen += 1
        try:
            pid, fen, moves = row[0], row[1], row[2]
            rating, dev, pop, plays = int(row[3]), int(row[4]), int(row[5]), int(row[6])
        except ValueError:
            continue
        if dev > 90 or pop < 80 or plays < 300:
            continue
        mv = moves.split()
        if len(mv) < 2 or len(mv) > 24 or "|" in fen or len(pid) > 12:
            continue
        bits = 0
        for t in row[7].split():
            if t in BIT and BIT[t]:
                bits |= 1 << BIT[t]
        b = band(rating)
        wanted = [k for k in range(1, len(THEMES)) if bits >> k & 1 and counts.get((k, b), 0) < per_bucket]
        # Puzzles with no listed theme still feed the "mix" pool a little.
        if not wanted and counts.get((0, b), 0) >= per_bucket:
            continue
        for k in wanted or [0]:
            counts[(k, b)] = counts.get((k, b), 0) + 1
        picked.append("%s|%d|%x|%s|%s" % (pid, rating, bits, fen, " ".join(mv)))
    with open(out, "w", newline="\n") as f:
        f.write("\n".join(picked) + "\n")
    print("read %d puzzles, kept %d" % (seen, len(picked)))
    for k, t in enumerate(THEMES):
        if k:
            print("  %-17s %s" % (t, " ".join("%3d" % counts.get((k, b), 0) for b in range(5))))
    if len(picked) < 500:
        sys.exit("too few puzzles; is the input the Lichess puzzle CSV?")


if __name__ == "__main__":
    main()
