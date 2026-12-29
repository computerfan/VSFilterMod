#include "platform_api_vmcore.h"
#include "platform_api_extension.h"

int os_dumps_proc_mem_info(char* out, unsigned n)
{
    if(n) out[0]='\0';
    return -1;
}
int bh_platform_init(void) { return 0; }
void bh_platform_destroy(void) {}
void* os_malloc(unsigned n) { return malloc(n); }
void* os_realloc(void* p, unsigned n) { return realloc(p, n); }
void os_free(void* p) { free(p); }
int os_vprintf(const char* fmt, va_list args) { return vfprintf(stderr,fmt,args); }
int os_printf(const char* fmt, ...)
{
    va_list args;
    va_start(args,fmt);
    int result = os_vprintf(fmt,args);
    va_end(args);
    return result;
}
uint64 os_time_get_boot_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
uint64 os_time_thread_cputime_us(void) { return os_time_get_boot_us(); }
korp_tid os_self_thread(void) { return pthread_self(); }
uint8* os_thread_get_stack_boundary(void) { return NULL; }
unsigned os_getpagesize(void) { return (unsigned)sysconf(_SC_PAGESIZE); }
int os_mutex_init(korp_mutex* m) { return pthread_mutex_init(m,NULL); }
int os_mutex_lock(korp_mutex* m) { return pthread_mutex_lock(m); }
int os_mutex_unlock(korp_mutex* m) { return pthread_mutex_unlock(m); }
int os_mutex_destroy(korp_mutex* m) { return pthread_mutex_destroy(m); }
int os_mutex_trylock(korp_mutex* m) { return pthread_mutex_trylock(m); }
int os_recursive_mutex_init(korp_mutex* m)
{
    pthread_mutexattr_t a;
    if(pthread_mutexattr_init(&a)) return -1;
    int ret=pthread_mutexattr_settype(&a,PTHREAD_MUTEX_RECURSIVE);
    if(!ret) ret=pthread_mutex_init(m,&a);
    pthread_mutexattr_destroy(&a);
    return ret;
}
// The interpreter has explicit bounds checks. Only anonymous data pages
// are needed for its fixed, validated linear memory.
void* os_mmap(void* hint, size_t n, int prot, int flags, os_file_handle file)
{
    if(hint || file!=-1 || flags || (prot & MMAP_PROT_EXEC)) return NULL;
    return calloc(1,n);
}
void os_munmap(void* p, size_t n) { (void)n; free(p); }
void* os_mremap(void* p, size_t old, size_t n) { return os_mremap_slow(p,old,n); }
void* os_mem_commit(void* p, size_t n, int flags)
{
    (void)n;
    return flags & MMAP_PROT_EXEC ? NULL : p;
}
void os_mem_decommit(void* p, size_t n) { memset(p,0,n); }
int os_mprotect(void* p, size_t n, int prot)
{
    (void)p; (void)n;
    return prot & MMAP_PROT_EXEC ? -1 : 0;
}
