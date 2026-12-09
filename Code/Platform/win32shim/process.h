/* Non-Windows port: stand-in for <process.h>. Everything lives in the windows.h shim. */
#pragma once
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif
uintptr_t _beginthread(void (*start)(void *), unsigned stack_size, void *arg);
uintptr_t _beginthreadex(void *security, unsigned stack_size, unsigned (*start)(void *), void *arg, unsigned flags,
                         unsigned *thread_id);
void _endthreadex(unsigned code);
#ifdef __cplusplus
}
#endif
#define _getpid getpid
