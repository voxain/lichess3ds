/*
  3DS port glue for Stockfish (not part of upstream Stockfish).
  On the 3DS, std::thread/std::mutex are replaced by libctru primitives implemented in
  engine/port3ds.c. libctru's own headers can't be included here: its `Thread` typedef
  clashes with Stockfish's Thread class, so everything goes through this small C API.
  On other platforms the aliases map straight to the standard library.
*/
#ifndef PORT3DS_H_INCLUDED
#define PORT3DS_H_INCLUDED

#include <cstddef>

extern "C" {
void *port3ds_thread_create(void (*fn)(void *), void *arg, size_t stack_size);
void  port3ds_thread_join(void *handle);
void  port3ds_lock_init(int *lock);
void  port3ds_lock(int *lock);
void  port3ds_unlock(int *lock);
void  port3ds_cond_init(int *cond);
void  port3ds_cond_wait(int *cond, int *lock);
void  port3ds_cond_signal(int *cond);
void  port3ds_cond_broadcast(int *cond);
unsigned long long port3ds_time_ms(void);
}

#if defined(__3DS__)

class SfMutex {
public:
  int l;
  SfMutex() { port3ds_lock_init(&l); }
  void lock() { port3ds_lock(&l); }
  void unlock() { port3ds_unlock(&l); }
};

class SfLockGuard {
  SfMutex& m;
public:
  explicit SfLockGuard(SfMutex& mm) : m(mm) { m.lock(); }
  ~SfLockGuard() { m.unlock(); }
};

class SfUniqueLock {
  SfMutex& m;
  bool owns;
public:
  explicit SfUniqueLock(SfMutex& mm) : m(mm), owns(true) { m.lock(); }
  ~SfUniqueLock() { if (owns) m.unlock(); }
  void unlock() { if (owns) { m.unlock(); owns = false; } }
  SfMutex* mutex() { return &m; }
};

class SfCondVar {
  int c;
public:
  SfCondVar() { port3ds_cond_init(&c); }
  void notify_one() { port3ds_cond_signal(&c); }
  void notify_all() { port3ds_cond_broadcast(&c); }
  template <class Pred> void wait(SfUniqueLock& lk, Pred p) {
    while (!p()) port3ds_cond_wait(&c, &lk.mutex()->l);
  }
};

#else

#include <condition_variable>
#include <mutex>
typedef std::mutex SfMutex;
typedef std::lock_guard<std::mutex> SfLockGuard;
typedef std::unique_lock<std::mutex> SfUniqueLock;
typedef std::condition_variable SfCondVar;

#endif
#endif
