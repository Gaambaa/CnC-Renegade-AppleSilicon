/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Win32 events, mutexes, threads and DLL loading on top of the C++ standard library,
** pthreads and dlopen.
*/
#include <windows.h>
#include <process.h>

#include "win32shim_internal.h"

#include <chrono>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>
#include <climits>
#include <cstdlib>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <thread>

#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>

using rebel_shim::HandleHeader;
using rebel_shim::HandleKind;

namespace {

struct EventObject {
  HandleKind kind = HandleKind::Event;
  std::mutex lock;
  std::condition_variable cv;
  bool manual_reset = false;
  bool signaled = false;
};

struct MutexObject {
  HandleKind kind = HandleKind::Mutex;
  std::recursive_timed_mutex lock;
};

// The thread's state outlives the handle: closing a thread handle does not stop the thread.
struct ThreadState {
  std::mutex lock;
  std::condition_variable cv;
  bool finished = false;
  DWORD exit_code = 0;
};

struct ThreadObject {
  HandleKind kind = HandleKind::Thread;
  std::shared_ptr<ThreadState> state = std::make_shared<ThreadState>();
  DWORD id = 0;
};

HandleKind kind_of(HANDLE h) { return static_cast<HandleHeader *>(h)->kind; }

// GetCurrentThread()/GetCurrentProcess() pseudo handles, as on Windows.
HANDLE const kCurrentProcess = (HANDLE)(intptr_t)-1;
HANDLE const kCurrentThread = (HANDLE)(intptr_t)-2;

template <class Pred> DWORD wait_on(std::unique_lock<std::mutex> &lk, std::condition_variable &cv, DWORD ms, Pred pred) {
  if (ms == INFINITE) {
    cv.wait(lk, pred);
    return WAIT_OBJECT_0;
  }
  return cv.wait_for(lk, std::chrono::milliseconds(ms), pred) ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
}

} // namespace

bool rebel_shim::Close_Sync_Handle(void *handle) {
  if (handle == kCurrentProcess || handle == kCurrentThread) return true;
  switch (kind_of(handle)) {
  case HandleKind::Event:
    delete static_cast<EventObject *>(handle);
    return true;
  case HandleKind::Mutex:
    delete static_cast<MutexObject *>(handle);
    return true;
  case HandleKind::Thread:
    delete static_cast<ThreadObject *>(handle);
    return true;
  default:
    return false;
  }
}

extern "C" {

/* ---------------------------------------------------------------- events */
HANDLE CreateEventA(LPSECURITY_ATTRIBUTES, BOOL manual_reset, BOOL initial_state, LPCSTR) {
  auto *e = new EventObject;
  e->manual_reset = manual_reset != FALSE;
  e->signaled = initial_state != FALSE;
  return e;
}

BOOL SetEvent(HANDLE h) {
  if (!h || kind_of(h) != HandleKind::Event) return FALSE;
  auto *e = static_cast<EventObject *>(h);
  {
    std::lock_guard<std::mutex> g(e->lock);
    e->signaled = true;
  }
  if (e->manual_reset)
    e->cv.notify_all();
  else
    e->cv.notify_one();
  return TRUE;
}

BOOL ResetEvent(HANDLE h) {
  if (!h || kind_of(h) != HandleKind::Event) return FALSE;
  auto *e = static_cast<EventObject *>(h);
  std::lock_guard<std::mutex> g(e->lock);
  e->signaled = false;
  return TRUE;
}

/* ---------------------------------------------------------------- mutexes */
HANDLE CreateMutexA(LPSECURITY_ATTRIBUTES, BOOL initial_owner, LPCSTR) {
  // Named mutexes are only used for "is another copy running" checks; a process-local
  // mutex is enough (macOS/iOS already prevent a second instance of an app bundle).
  SetLastError(0);
  auto *m = new MutexObject;
  if (initial_owner) m->lock.lock();
  return m;
}

BOOL ReleaseMutex(HANDLE h) {
  if (!h || kind_of(h) != HandleKind::Mutex) return FALSE;
  static_cast<MutexObject *>(h)->lock.unlock();
  return TRUE;
}

/* ---------------------------------------------------------------- waiting */
DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
  if (!h || h == INVALID_HANDLE_VALUE) return WAIT_FAILED;
  switch (kind_of(h)) {
  case HandleKind::Event: {
    auto *e = static_cast<EventObject *>(h);
    std::unique_lock<std::mutex> lk(e->lock);
    DWORD r = wait_on(lk, e->cv, ms, [e] { return e->signaled; });
    if (r == WAIT_OBJECT_0 && !e->manual_reset) e->signaled = false;
    return r;
  }
  case HandleKind::Mutex: {
    auto *m = static_cast<MutexObject *>(h);
    if (ms == INFINITE) {
      m->lock.lock();
      return WAIT_OBJECT_0;
    }
    return m->lock.try_lock_for(std::chrono::milliseconds(ms)) ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
  }
  case HandleKind::Thread: {
    std::shared_ptr<ThreadState> t = static_cast<ThreadObject *>(h)->state;
    std::unique_lock<std::mutex> lk(t->lock);
    return wait_on(lk, t->cv, ms, [&t] { return t->finished; });
  }
  default:
    return WAIT_FAILED;
  }
}

/* ---------------------------------------------------------------- threads */
static HANDLE start_thread(DWORD (*fn)(void *), void *arg, LPDWORD id_out) {
  auto *t = new ThreadObject;
  static std::atomic<DWORD> next_id{1};
  t->id = next_id++;
  if (id_out) *id_out = t->id;
  std::shared_ptr<ThreadState> state = t->state;
  std::thread([state, fn, arg] {
    DWORD code = fn(arg);
    std::lock_guard<std::mutex> g(state->lock);
    state->exit_code = code;
    state->finished = true;
    state->cv.notify_all();
  }).detach();
  return t;
}

HANDLE CreateThread(LPSECURITY_ATTRIBUTES, size_t, LPTHREAD_START_ROUTINE start, LPVOID param, DWORD flags,
                    LPDWORD thread_id) {
  if (flags & CREATE_SUSPENDED) fprintf(stderr, "[win32shim] CreateThread: CREATE_SUSPENDED not supported\n");
  return start_thread(reinterpret_cast<DWORD (*)(void *)>(start), param, thread_id);
}

uintptr_t _beginthread(void(__cdecl *start)(void *), unsigned, void *arg) {
  struct Ctx {
    void (*fn)(void *);
    void *arg;
  };
  // Return a real thread handle: callers wait on it (WWAudio's delayed-release thread at
  // shutdown), and the old placeholder value 1 crashed WaitForSingleObject. Windows closes
  // this handle by itself when the thread ends; here it is simply never freed.
  auto *ctx = new Ctx{start, arg};
  DWORD (*trampoline)(void *) = [](void *p) -> DWORD {
    auto *c = static_cast<Ctx *>(p);
    c->fn(c->arg);
    delete c;
    return 0;
  };
  return reinterpret_cast<uintptr_t>(start_thread(trampoline, ctx, nullptr));
}

uintptr_t _beginthreadex(void *, unsigned, unsigned (*start)(void *), void *arg, unsigned flags, unsigned *thread_id) {
  if (flags & CREATE_SUSPENDED) fprintf(stderr, "[win32shim] _beginthreadex: CREATE_SUSPENDED not supported\n");
  static_assert(sizeof(unsigned) == sizeof(DWORD), "thread entry points must match");
  return reinterpret_cast<uintptr_t>(start_thread(reinterpret_cast<DWORD (*)(void *)>(start), arg, thread_id));
}

void _endthreadex(unsigned) { pthread_exit(nullptr); }

BOOL GetExitCodeThread(HANDLE h, LPDWORD code) {
  if (!h || kind_of(h) != HandleKind::Thread) return FALSE;
  ThreadState &t = *static_cast<ThreadObject *>(h)->state;
  std::lock_guard<std::mutex> g(t.lock);
  if (code) *code = t.finished ? t.exit_code : STILL_ACTIVE;
  return TRUE;
}

BOOL TerminateThread(HANDLE h, DWORD) {
  // Not possible safely with pthreads. The engine only uses it as a last resort on exit.
  fprintf(stderr, "[win32shim] TerminateThread(%p) ignored\n", h);
  return FALSE;
}

BOOL SetThreadPriority(HANDLE, int) { return TRUE; }
int GetThreadPriority(HANDLE) { return THREAD_PRIORITY_NORMAL; }
BOOL SwitchToThread(void) {
  sched_yield();
  return TRUE;
}

/* ---------------------------------------------------------------- dynamic libraries */
static std::string executable_dir() {
#ifdef __APPLE__
  char buf[4096];
  uint32_t size = sizeof(buf);
  if (_NSGetExecutablePath(buf, &size) != 0) return std::string();
  char resolved[PATH_MAX];
  std::string exe = realpath(buf, resolved) ? resolved : buf;
#else
  char buf[4096];
  ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (n <= 0) return std::string();
  buf[n] = 0;
  std::string exe = buf;
#endif
  size_t slash = exe.find_last_of('/');
  return slash == std::string::npos ? std::string() : exe.substr(0, slash);
}

HMODULE LoadLibraryA(LPCSTR name) {
  if (!name) return nullptr;
  std::string path = name;
  for (char &c : path)
    if (c == '\\') c = '/';
  // "scripts.dll" -> "libscripts.dylib" next to the executable, then the name as given.
  std::string base = path.substr(path.find_last_of('/') + 1);
  std::string stem = base.substr(0, base.find_last_of('.'));
  for (char &c : stem) c = (char)tolower((unsigned char)c);
  // Windows DLLs provided by a differently named library on this port.
  static const struct {
    const char *dll;
    const char *library;
  } aliases[] = {{"d3d9", "libdxvk_d3d9.dylib"}};
  std::vector<std::string> names;
  for (const auto &a : aliases)
    if (stem == a.dll) names.push_back(a.library);
  names.push_back("lib" + stem + ".dylib");
  names.push_back(stem + ".dylib");
  // dlopen() does not search the executable's folder (the game runs from its data folder).
  std::vector<std::string> candidates;
  std::string exe_dir = executable_dir();
  for (const std::string &n : names)
    if (!exe_dir.empty()) {
      candidates.push_back(exe_dir + "/" + n);
      candidates.push_back(exe_dir + "/../Frameworks/" + n); // inside an app bundle
    }
  for (const std::string &n : names)
    candidates.push_back(n);
  candidates.push_back(path);
  for (const std::string &c : candidates) {
    if (void *h = dlopen(c.c_str(), RTLD_NOW | RTLD_LOCAL)) return (HMODULE)h;
  }
  fprintf(stderr, "[win32shim] LoadLibrary(%s) failed: %s\n", name, dlerror());
  return nullptr;
}

BOOL FreeLibrary(HMODULE module) { return module && dlclose(module) == 0; }

FARPROC GetProcAddress(HMODULE module, LPCSTR name) {
  if (!module || !name) return nullptr;
  return (FARPROC)dlsym(module, name);
}

} // extern "C"
