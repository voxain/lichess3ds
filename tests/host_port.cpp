// Host stand-in for engine/port3ds.c so the Stockfish wrapper can be tested on a PC.
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <thread>

extern "C" {
void *port3ds_thread_create(void (*fn)(void *), void *arg, size_t) { return new std::thread(fn, arg); }
void port3ds_thread_join(void *h) { auto *t = static_cast<std::thread *>(h); t->join(); delete t; }
void port3ds_lock_init(int *) {}
void port3ds_lock(int *) {}
void port3ds_unlock(int *) {}
void port3ds_cond_init(int *) {}
void port3ds_cond_wait(int *, int *) {}
void port3ds_cond_signal(int *) {}
void port3ds_cond_broadcast(int *) {}
unsigned long long port3ds_time_ms(void)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}
}
