#ifndef ENGINE_CORE_H
#define ENGINE_CORE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int ok;
    int cp;        /* centipawns from the side to move's point of view (+-100000 for mate) */
    int mate;      /* moves to mate (>0 side to move mates, <0 gets mated), 0 if none */
    int depth;
    char best[6];  /* UCI */
    char pv[64];   /* first moves of the principal variation, UCI, space separated */
} SfResult;

int  sfcore_init(int hash_mb);
void sfcore_new_game(void);
void sfcore_stop(void);
/* skill 0..20 (20 = full strength). Returns 1 when out holds a result. */
int  sfcore_search(const char *fen, int movetime_ms, int depth, int skill, SfResult *out);

#ifdef __cplusplus
}
#endif
#endif
