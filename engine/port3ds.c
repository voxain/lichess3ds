/* libctru implementations of the primitives Stockfish needs (see stockfish/port3ds.h). */
#include <3ds.h>
#include <stddef.h>

static int engine_core(void)
{
    /* New 3DS: run the search on the extra core when the system allows it. */
    static int core = -3;
    if (core == -3) {
        bool is_new = false;
        APT_CheckNew3DS(&is_new);
        core = is_new ? 2 : -2;
    }
    return core;
}

void *port3ds_thread_create(void (*fn)(void *), void *arg, size_t stack_size)
{
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* Lower priority than the UI and network threads: search only uses spare CPU time. */
    int p = prio + 2 > 0x3F ? 0x3F : prio + 2;
    Thread t = NULL;
    if (engine_core() != -2) t = threadCreate(fn, arg, stack_size, p, engine_core(), false);
    if (!t) t = threadCreate(fn, arg, stack_size, p, -2, false);
    return t;
}

void port3ds_thread_join(void *handle)
{
    if (!handle) return;
    threadJoin((Thread)handle, U64_MAX);
    threadFree((Thread)handle);
}

void port3ds_lock_init(int *lock) { LightLock_Init((LightLock *)lock); }
void port3ds_lock(int *lock) { LightLock_Lock((LightLock *)lock); }
void port3ds_unlock(int *lock) { LightLock_Unlock((LightLock *)lock); }
void port3ds_cond_init(int *cond) { CondVar_Init((CondVar *)cond); }
void port3ds_cond_wait(int *cond, int *lock) { CondVar_Wait((CondVar *)cond, (LightLock *)lock); }
void port3ds_cond_signal(int *cond) { CondVar_Signal((CondVar *)cond); }
void port3ds_cond_broadcast(int *cond) { CondVar_Broadcast((CondVar *)cond); }
unsigned long long port3ds_time_ms(void) { return osGetTime(); }
