/* Minimal thread, mutex and sleep for the examples: Win32 on Windows, pthreads elsewhere (C11 <threads.h> is missing
 * from MinGW-w64 and older MSVC). */
#ifndef RAYUI_THREAD_SHIM_H
#define RAYUI_THREAD_SHIM_H
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef HANDLE shim_thread;
typedef CRITICAL_SECTION shim_mutex;
typedef struct { int (*fn)(void *); void *arg; } shim_start;
static DWORD WINAPI shim_tramp(LPVOID p) { shim_start s = *(shim_start *)p; HeapFree(GetProcessHeap(), 0, p); return (DWORD)s.fn(s.arg); }
static inline int shim_thread_create(shim_thread *t, int (*fn)(void *), void *arg) {
    shim_start *s = HeapAlloc(GetProcessHeap(), 0, sizeof *s);
    if (!s) return -1;
    s->fn = fn; s->arg = arg;
    *t = CreateThread(NULL, 0, shim_tramp, s, 0, NULL);
    return *t ? 0 : -1;
}
static inline void shim_thread_join(shim_thread t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
static inline void shim_mutex_init(shim_mutex *m) { InitializeCriticalSection(m); }
static inline void shim_lock(shim_mutex *m) { EnterCriticalSection(m); }
static inline void shim_unlock(shim_mutex *m) { LeaveCriticalSection(m); }
static inline void shim_sleep_s(double s) { Sleep((DWORD)(s * 1000.0)); }
#else
#include <pthread.h>
#include <time.h>
typedef pthread_t shim_thread;
typedef pthread_mutex_t shim_mutex;
typedef struct { int (*fn)(void *); void *arg; } shim_start;
static void *shim_tramp(void *p) { shim_start s = *(shim_start *)p; free(p); s.fn(s.arg); return NULL; }
static inline int shim_thread_create(shim_thread *t, int (*fn)(void *), void *arg) {
    shim_start *s = malloc(sizeof *s);
    if (!s) return -1;
    s->fn = fn; s->arg = arg;
    return pthread_create(t, NULL, shim_tramp, s);
}
static inline void shim_thread_join(shim_thread t) { pthread_join(t, NULL); }
static inline void shim_mutex_init(shim_mutex *m) { pthread_mutex_init(m, NULL); }
static inline void shim_lock(shim_mutex *m) { pthread_mutex_lock(m); }
static inline void shim_unlock(shim_mutex *m) { pthread_mutex_unlock(m); }
static inline void shim_sleep_s(double s) {
    struct timespec ts = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    nanosleep(&ts, NULL);
}
#endif
#endif
