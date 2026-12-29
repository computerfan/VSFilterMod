#pragma once

// WAMR interpreter only. No application imports, executable pages or file IO.
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#ifdef __EMSCRIPTEN__
// wasi-libc already declares these types in its system headers.
#include <wasi/api.h>
#define _PLATFORM_WASI_TYPES_H
#endif

#define BH_APPLET_PRESERVED_STACK_SIZE (32 * 1024)
#define BH_THREAD_DEFAULT_PRIORITY 0
#define OS_THREAD_MUTEX_INITIALIZER PTHREAD_MUTEX_INITIALIZER
#define os_thread_local_attribute __thread
typedef pthread_t korp_thread;
typedef pthread_t korp_tid;
typedef pthread_mutex_t korp_mutex;
typedef pthread_rwlock_t korp_rwlock;
typedef pthread_cond_t korp_cond;
typedef void* korp_sem;
typedef void* os_dir_stream;
typedef int os_file_handle;
typedef int os_raw_file_handle;
typedef int bh_socket_t;
static inline os_file_handle os_get_invalid_handle(void) { return -1; }
unsigned os_getpagesize(void);
void* os_mem_commit(void* p, size_t n, int flags);
void os_mem_decommit(void* p, size_t n);
