/*
** Command & Conquer Renegade(tm)
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** StaticRecursiveMutex: a recursive mutex for objects with static storage duration.
**
** Several engine globals lock a mutex from constructors of other globals. MSVC builds the
** mutex before any of those run; libc++'s std::recursive_mutex is only built during dynamic
** initialization, in an unspecified order across files, and locking it before that throws.
** This one is constant-initialized, so it is usable from any static constructor, and it is
** never destroyed, so it stays usable from static destructors too.
*/
#pragma once

#include <mutex>

#ifdef _WIN32
using StaticRecursiveMutex = std::recursive_mutex;
#else
#include <pthread.h>

#if defined(PTHREAD_RECURSIVE_MUTEX_INITIALIZER)
#define REBEL_RECURSIVE_MUTEX_INIT PTHREAD_RECURSIVE_MUTEX_INITIALIZER
#else
#define REBEL_RECURSIVE_MUTEX_INIT PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP
#endif

class StaticRecursiveMutex {
public:
  constexpr StaticRecursiveMutex() = default;
  StaticRecursiveMutex(const StaticRecursiveMutex &) = delete;
  StaticRecursiveMutex &operator=(const StaticRecursiveMutex &) = delete;

  void lock() { pthread_mutex_lock(&Mutex); }
  bool try_lock() { return pthread_mutex_trylock(&Mutex) == 0; }
  void unlock() { pthread_mutex_unlock(&Mutex); }

private:
  pthread_mutex_t Mutex = REBEL_RECURSIVE_MUTEX_INIT;
};
#endif
