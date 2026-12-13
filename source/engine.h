#ifndef ENGINE_H
#define ENGINE_H

/* Asynchronous access to the on-device Stockfish 11 engine. Requests run one at a time on a
 * background thread; the newest request replaces any queued one. */

typedef struct {
    int id;        /* request id from engine_go() */
    int ok;        /* 0: no legal moves (mate/stalemate) or engine unavailable */
    int cp;        /* centipawns, side to move's view (+-100000 for mate) */
    int mate;      /* >0: side to move mates in N, <0: gets mated in N, 0: none */
    int depth;
    char best[6];
    char pv[64];
    int tag;       /* caller's tag, passed through */
} EngineResult;

void engine_start(void);          /* begins initialising in the background (idempotent) */
int  engine_ready(void);          /* 1 once initialised */
void engine_shutdown(void);

/* Queues a search. skill 0..20 (20 = full strength). Returns the request id. */
int  engine_go(const char *fen, int movetime_ms, int skill, int tag);
void engine_stop(void);           /* ends the running search early (it still reports a result) */
void engine_cancel(void);         /* drops queued requests and stops the running one, no result */
int  engine_busy(void);
int  engine_poll(EngineResult *out); /* 1 when a finished result is returned */
void engine_new_game(void);

#endif
