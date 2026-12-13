/* Background worker around the Stockfish wrapper (engine_core.cpp). */
#include <3ds.h>
#include <stdio.h>
#include <string.h>

#include "../source/engine.h"
#include "engine_core.h"

void applog(const char *fmt, ...);

typedef struct { int id, movetime, skill, tag, valid; char fen[96]; } Req;

static Thread g_thread;
static LightLock g_lock;
static LightEvent g_ev;
static volatile int g_ready, g_quit, g_busy, g_started, g_newgame;
static volatile int g_cancel_id;          /* results of requests <= this id are dropped */
static Req g_pending;
static int g_next_id;
static EngineResult g_result;
static int g_has_result;

static void worker(void *arg)
{
    (void)arg;
    u64 t0 = osGetTime();
    bool is_new = false;
    APT_CheckNew3DS(&is_new);
    sfcore_init(is_new ? 16 : 8); /* hash MB: Old 3DS has much less memory */
    applog("engine: Stockfish 11 ready in %llu ms", (unsigned long long)(osGetTime() - t0));
    g_ready = 1;
    while (!g_quit) {
        LightEvent_Wait(&g_ev);
        for (;;) {
            if (g_quit) break;
            LightLock_Lock(&g_lock);
            Req r = g_pending;
            g_pending.valid = 0;
            int ng = g_newgame;
            g_newgame = 0;
            if (r.valid) g_busy = 1;
            LightLock_Unlock(&g_lock);
            if (ng) sfcore_new_game();
            if (!r.valid) break;

            SfResult sr;
            u64 s0 = osGetTime();
            int ok = sfcore_search(r.fen, r.movetime, 0, r.skill, &sr);
            LightLock_Lock(&g_lock);
            if (r.id > g_cancel_id) {
                memset(&g_result, 0, sizeof g_result);
                g_result.id = r.id;
                g_result.tag = r.tag;
                g_result.ok = ok;
                if (ok) {
                    g_result.cp = sr.cp;
                    g_result.mate = sr.mate;
                    g_result.depth = sr.depth;
                    memcpy(g_result.best, sr.best, sizeof g_result.best);
                    memcpy(g_result.pv, sr.pv, sizeof g_result.pv);
                }
                g_has_result = 1;
            }
            g_busy = 0;
            LightLock_Unlock(&g_lock);
            (void)s0;
        }
    }
}

void engine_start(void)
{
    if (g_started) return;
    g_started = 1;
    LightLock_Init(&g_lock);
    LightEvent_Init(&g_ev, RESET_ONESHOT);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* The worker only waits for searches; the search itself runs on Stockfish's own thread. */
    g_thread = threadCreate(worker, NULL, 0x40000, prio + 1 > 0x3F ? 0x3F : prio + 1, -2, false);
    if (!g_thread) { applog("engine: thread create failed"); g_started = 0; }
}

int engine_ready(void) { return g_ready; }
int engine_busy(void) { return g_busy || g_pending.valid; }

int engine_go(const char *fen, int movetime_ms, int skill, int tag)
{
    if (!g_started) engine_start();
    LightLock_Lock(&g_lock);
    int id = ++g_next_id;
    g_pending.id = id;
    g_pending.movetime = movetime_ms;
    g_pending.skill = skill;
    g_pending.tag = tag;
    g_pending.valid = 1;
    snprintf(g_pending.fen, sizeof g_pending.fen, "%s", fen);
    LightLock_Unlock(&g_lock);
    if (g_busy) sfcore_stop(); /* newest request wins */
    LightEvent_Signal(&g_ev);
    return id;
}

void engine_stop(void)
{
    if (g_busy) sfcore_stop();
}

void engine_cancel(void)
{
    LightLock_Lock(&g_lock);
    g_pending.valid = 0;
    g_cancel_id = g_next_id;
    g_has_result = 0;
    LightLock_Unlock(&g_lock);
    if (g_busy) sfcore_stop();
}

void engine_new_game(void)
{
    LightLock_Lock(&g_lock);
    g_newgame = 1;
    LightLock_Unlock(&g_lock);
    if (g_started) LightEvent_Signal(&g_ev);
}

int engine_poll(EngineResult *out)
{
    if (!g_started) return 0;
    LightLock_Lock(&g_lock);
    int has = g_has_result;
    if (has) { *out = g_result; g_has_result = 0; }
    LightLock_Unlock(&g_lock);
    return has;
}

void engine_shutdown(void)
{
    if (!g_thread) return;
    g_quit = 1;
    sfcore_stop();
    LightEvent_Signal(&g_ev);
    /* Never block on exit: a search ends within its time limit, but don't wait for it. */
    threadJoin(g_thread, 2000000000ULL);
    g_thread = NULL;
}
