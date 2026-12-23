#include "vsfm_wamr.h"
#include "wasm_runtime.h"
#if WASM_ENABLE_FAST_JIT != 0
#include "jit_codecache.h"
#include "jit_compiler.h"
#endif

// modules have no imports, so that nothing is ever called through here
void
invokeNative(void (*f)(void), uint32 *args, uint32 n)
{
    (void)f;
    (void)args;
    (void)n;
    abort();
}

// of parts of WAMR that are not here: its C API and its clock
struct wasm_trap_t;
void
wasm_trap_delete(struct wasm_trap_t *trap)
{
    (void)trap;
}

uint64
bh_get_tick_ms(void)
{
    return 0;
}

int
vsfm_wamr_start(void)
{
    RuntimeInitArgs a;
    memset(&a, 0, sizeof(a));
    a.mem_alloc_type = Alloc_With_System_Allocator;
    a.running_mode = Mode_Interp;
    a.fast_jit_code_cache_size = 32 << 20;
    if (!wasm_runtime_full_init(&a))
        return 0;
    return vsfm_wamr_run() ? 2 : 1;
}

void
vsfm_wamr_stop(void)
{
    vsfm_wamr_write();
    wasm_runtime_destroy();
}

void
vsfm_wamr_write(void)
{
#if WASM_ENABLE_FAST_JIT != 0
    jit_code_cache_run(false);
#endif
}

bool
vsfm_wamr_run(void)
{
#if WASM_ENABLE_FAST_JIT != 0
    return jit_code_cache_run(true);
#else
    return false;
#endif
}

bool
vsfm_wamr_compiled(wasm_module_t module)
{
#if WASM_ENABLE_FAST_JIT != 0
    WASMModule *m = (WASMModule *)module;
    uint32 i;
    for (i = 0; i < m->function_count; i++)
        if (!jit_compiler_is_compiled(m, m->import_function_count + i))
            return false;
    return true;
#else
    (void)module;
    return false;
#endif
}

unsigned char *
vsfm_wamr_memory(wasm_module_inst_t inst, unsigned *size)
{
    WASMMemoryInstance *m = wasm_get_default_memory((WASMModuleInstance *)inst);
    *size = m ? (unsigned)m->memory_data_size : 0;
    return m ? m->memory_data : NULL;
}

unsigned char *
vsfm_wamr_globals(wasm_module_inst_t inst, unsigned *size)
{
    WASMModuleInstance *m = (WASMModuleInstance *)inst;
    *size = m->global_data_size;
    return m->global_data;
}
