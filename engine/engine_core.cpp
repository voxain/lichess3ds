/*
  Thin C interface over Stockfish 11 (GPLv3, see engine/stockfish/Copying.txt).
  Not part of upstream Stockfish. All calls come from the single engine worker thread
  (engine.c), except sfcore_stop(), which only sets an atomic flag.
*/
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <sstream>
#include <string>

#include "stockfish/bitboard.h"
#include "stockfish/endgame.h"
#include "stockfish/movegen.h"
#include "stockfish/position.h"
#include "stockfish/search.h"
#include "stockfish/syzygy/tbprobe.h"
#include "stockfish/thread.h"
#include "stockfish/tt.h"
#include "stockfish/uci.h"

#include "engine_core.h"

namespace PSQT { void init(); }

extern "C" int sfcore_init(int hash_mb)
{
    UCI::init(Options);
    PSQT::init();
    Bitboards::init();
    Position::init();
    Bitbases::init();
    Endgames::init();
    Threads.set(1);                              /* must exist before the hash is resized */
    Options["Hash"] = std::to_string(hash_mb);   /* resizes the transposition table */
    Search::clear();
    return 0;
}

extern "C" void sfcore_new_game(void)
{
    Search::clear();
}

extern "C" void sfcore_stop(void)
{
    Threads.stop = true;
}

static int to_cp(Value v, int *mate)
{
    *mate = 0;
    if (abs(v) < VALUE_MATE - MAX_PLY)
        return int(v) * 100 / int(PawnValueEg);
    *mate = (v > 0 ? VALUE_MATE - v + 1 : -VALUE_MATE - v) / 2;
    return v > 0 ? 100000 : -100000;
}

extern "C" int sfcore_search(const char *fen, int movetime_ms, int depth, int skill, SfResult *out)
{
    memset(out, 0, sizeof *out);
    Options["Skill Level"] = std::to_string(skill < 0 ? 20 : skill > 20 ? 20 : skill);
    Options["MultiPV"] = std::string("1");

    StateListPtr states(new std::deque<StateInfo>(1));
    Position pos;
    pos.set(fen, false, &states->back(), Threads.main());

    if (MoveList<LEGAL>(pos).size() == 0)
        return 0; /* mate or stalemate: nothing to search */

    Search::LimitsType limits;
    limits.startTime = now();
    if (movetime_ms > 0) limits.movetime = movetime_ms;
    if (depth > 0) limits.depth = depth;
    if (movetime_ms <= 0 && depth <= 0) limits.depth = 10;

    Threads.start_thinking(pos, states, limits, false);
    Threads.main()->wait_for_search_finished();

    Thread *th = Threads.main();
    if (th->rootMoves.empty()) return 0;
    const Search::RootMove &rm = th->rootMoves[0];
    Value v = rm.score != -VALUE_INFINITE ? rm.score : rm.previousScore;
    out->cp = to_cp(v, &out->mate);
    out->depth = th->completedDepth;
    std::string best = UCI::move(rm.pv[0], false);
    snprintf(out->best, sizeof out->best, "%s", best.c_str());
    std::string pv;
    for (size_t i = 0; i < rm.pv.size() && i < 8; i++) {
        if (i) pv += ' ';
        pv += UCI::move(rm.pv[i], false);
    }
    snprintf(out->pv, sizeof out->pv, "%s", pv.c_str());
    out->ok = 1;
    return 1;
}
