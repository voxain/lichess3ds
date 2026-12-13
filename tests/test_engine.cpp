// Host test for the Stockfish wrapper: mate-in-one, a hanging queen, skill levels.
#include <cstdio>
#include <cstring>
#include "../engine/engine_core.h"

static int fails = 0;

static void expect(const char *name, const char *fen, int ms, int skill, const char *want_best, int want_mate)
{
    SfResult r;
    int ok = sfcore_search(fen, ms, 0, skill, &r);
    int pass = ok && (!want_best || !strcmp(r.best, want_best)) && (!want_mate || r.mate == want_mate);
    printf("%-22s best %-5s cp %7d mate %2d depth %2d pv [%s] %s\n", name, r.best, r.cp, r.mate, r.depth, r.pv,
           pass ? "ok" : "FAIL");
    if (!pass) fails++;
}

int main()
{
    sfcore_init(16);
    expect("mate in one", "6k1/5ppp/8/8/8/8/5PPP/R5K1 w - - 0 1", 300, 20, "a1a8", 1);
    expect("hanging queen", "rnb1kbnr/pppp1ppp/8/4p1q1/3P4/8/PPP1PPPP/RN1QKBNR w KQkq - 0 1", 500, 20, NULL, 0);
    expect("start, weak skill", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 200, 1, NULL, 0);
    SfResult r;
    int none = sfcore_search("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1", 100, 0, 20, &r); /* stalemate */
    printf("stalemate              result %d %s\n", none, none ? "FAIL" : "ok");
    if (none) fails++;
    printf(fails ? "%d FAILURE(S)\n" : "ENGINE TESTS PASSED\n", fails);
    return fails != 0;
}
