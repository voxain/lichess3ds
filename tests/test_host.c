/* Host-side tests for the portable parts (chess rules + JSON).
 * Build: cc -O2 -I../source test_host.c ../source/chess.c ../source/json.c -o test && ./test */
#include <stdio.h>
#include <string.h>
#include "chess.h"
#include "json.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static void perft_case(const char *fen, int depth, unsigned long long expect)
{
    Position p;
    CHECK(pos_from_fen(&p, fen), "fen parse %s", fen);
    unsigned long long got = perft(&p, depth);
    CHECK(got == expect, "perft(%d) %s: got %llu want %llu", depth, fen, got, expect);
    printf("perft %-70.70s d%d = %llu %s\n", fen, depth, got, got == expect ? "ok" : "MISMATCH");
}

static void san_line(const char *moves, const char *expect)
{
    Position p;
    pos_startpos(&p);
    char buf[512] = "", tok[8];
    const char *s = moves;
    while (*s) {
        int n = 0;
        while (*s == ' ') s++;
        while (*s && *s != ' ' && n < 7) tok[n++] = *s++;
        tok[n] = 0;
        if (!n) break;
        Move m;
        if (!parse_uci(&p, tok, &m)) { CHECK(0, "illegal %s", tok); return; }
        char san[12];
        move_to_san(&p, m, san);
        if (buf[0]) strcat(buf, " ");
        strcat(buf, san);
        make_move(&p, m);
    }
    CHECK(!strcmp(buf, expect), "san: got '%s' want '%s'", buf, expect);
}

int main(void)
{
    /* Standard perft reference positions (chessprogramming.org) */
    perft_case("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 4, 197281ULL);
    perft_case("r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 3, 97862ULL);
    perft_case("8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 5, 674624ULL);
    perft_case("r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 4, 422333ULL);
    perft_case("rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 3, 62379ULL);

    san_line("e2e4 e7e5 g1f3 b8c6 f1b5 a7a6 b5c6 d7c6 e1g1", "e4 e5 Nf3 Nc6 Bb5 a6 Bxc6 dxc6 O-O");
    san_line("f2f3 e7e5 g2g4 d8h4", "f3 e5 g4 Qh4#");
    san_line("e2e4 d7d5 e4e5 f7f5 e5f6", "e4 d5 e5 f5 exf6");
    /* king-takes-rook castling input is normalised */
    san_line("e2e4 e7e5 g1f3 b8c6 f1c4 f8c5 e1h1", "e4 e5 Nf3 Nc6 Bc4 Bc5 O-O");

    /* SAN parsing round trip and PGN tokens */
    {
        Position p;
        pos_startpos(&p);
        const char *line[] = {"e4", "e5", "Nf3", "Nc6", "Bb5", "a6", "Bxc6", "dxc6", "0-0", "Bg4", "h3", "h5!?", "hxg4", "hxg4", "Ne1", "Qh4", "d4", "Qh2#"};
        int okc = 1;
        for (size_t i = 0; i < sizeof line / sizeof line[0]; i++) {
            Move m;
            if (!parse_san(&p, line[i], &m)) { okc = 0; printf("  SAN fail at %s\n", line[i]); break; }
            make_move(&p, m);
        }
        CHECK(okc, "parse_san line");
        Move none;
        CHECK(!parse_san(&p, "e4", &none), "no move after mate");
        char fen[100];
        pos_startpos(&p);
        pos_to_fen(&p, fen, sizeof fen);
        CHECK(!strcmp(fen, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"), "fen: %s", fen);
        Position q;
        pos_from_fen(&q, "4k3/P7/8/8/8/8/8/4K3 w - - 0 1");
        Move pm;
        CHECK(parse_san(&q, "a8=Q+", &pm) && pm.promo == QUEEN, "promotion SAN");
        CHECK(parse_san(&q, "a8Q", &pm) && pm.promo == QUEEN, "promotion SAN without =");
    }
    {
        static char toks[256];
        toks[0] = 0;
        const char *pgn = "[Result \"*\"]\r\n[FEN \"3rb3/5pk1/2n1pn1p/rp3Pp1/6P1/1P2B2P/2R3BK/R3N3 w - - 0 1\"]\r\n\r\n1.Rxa5 Nxa5 {nice} 2.Bb6 (2.Bd2 Nc6) Rd1 $1 3.Bxa5 *";
        struct { char *buf; } ud = { toks };
        int collect(const char *san, void *u2) { strcat(((char **)u2)[0], san); strcat(((char **)u2)[0], " "); return 1; }
        pgn_tokens(pgn, collect, &ud);
        CHECK(!strcmp(toks, "Rxa5 Nxa5 Bb6 Rd1 Bxa5 "), "pgn tokens: '%s'", toks);
    }
    {
        Position p;
        pos_from_fen(&p, "8/8/4k3/8/8/2B5/8/4K3 w - - 0 1");
        CHECK(is_insufficient_material(&p), "K+B v K insufficient");
        pos_from_fen(&p, "8/8/4k3/8/8/2B5/8/4K2R w - - 0 1");
        CHECK(!is_insufficient_material(&p), "rook is sufficient");
    }

    /* JSON */
    const char *txt = "{\"type\":\"gameState\",\"moves\":\"e2e4 e7e5\",\"wtime\":600000,"
                      "\"wdraw\":false,\"n\":null,\"a\":[1,2,{\"x\":\"\\u00e9\\ud83d\\ude00\\\"q\"}]}";
    JNode *j = json_parse(txt);
    CHECK(j != NULL, "json parse");
    CHECK(!strcmp(json_str(j, "type", ""), "gameState"), "json str");
    CHECK(json_num(j, "wtime", 0) == 600000, "json num");
    CHECK(json_bool(j, "wdraw", 1) == 0, "json bool");
    JNode *a = json_get(j, "a");
    CHECK(a && a->type == J_ARR && a->child && a->child->next && a->child->next->next, "json arr");
    if (a && a->child && a->child->next && a->child->next->next) {
        const char *x = json_str(a->child->next->next, "x", "");
        CHECK(!strcmp(x, "\xc3\xa9\xf0\x9f\x98\x80\"q"), "json unicode: %s", x);
    }
    json_free(j);
    CHECK(json_parse("{\"a\":1,}") == NULL, "json reject trailing comma");
    CHECK(json_parse("{\"a\":1} x") == NULL, "json reject garbage");
    CHECK(json_parse("") == NULL, "json reject empty");

    {   /* offline puzzle pack format: FEN before the opponent's move, then UCI moves (Lichess DB 00008) */
        Position p;
        CHECK(pos_from_fen(&p, "r6k/pp2r2p/4Rp1Q/3p4/8/1N1P2R1/PqP2bPP/7K b - - 0 24"), "pack fen");
        char mv[] = "f2g3 e6e7 b2b1 b3c1 b1c1 h6c1";
        int n = 0;
        for (char *t = strtok(mv, " "); t; t = strtok(NULL, " ")) {
            Move m;
            if (!parse_uci(&p, t, &m)) { CHECK(0, "pack move %s illegal", t); break; }
            make_move(&p, m);
            n++;
        }
        CHECK(n == 6, "pack moves applied: %d", n);
    }
    printf(fails ? "\n%d FAILURE(S)\n" : "\nALL TESTS PASSED\n", fails);
    return fails != 0;
}
