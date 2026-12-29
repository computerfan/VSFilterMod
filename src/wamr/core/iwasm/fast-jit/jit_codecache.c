/*
 * Copyright (C) 2021 Intel Corporation.  All rights reserved.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include "jit_codecache.h"
#include "mem_alloc.h"
#include "jit_compiler.h"

static void *code_cache_pool = NULL;
static uint32 code_cache_pool_size = 0;
static mem_allocator_t code_cache_pool_allocator = NULL;
static bool writable = false;

bool
jit_code_cache_writable(void)
{
    return writable;
}

bool
jit_code_cache_init(uint32 code_cache_size)
{
    /* VSFilterMod: written first, run later, never both; see
       jit_code_cache_run() */
    int map_prot = MMAP_PROT_READ | MMAP_PROT_WRITE;
    int map_flags = MMAP_MAP_NONE;

#ifdef VMOD_OPTIONAL_JIT
    /* VSFilterMod: honour hosts which forbid generating executable code.
       Older systems may not have this query. VirtualProtect is still
       checked at each transition, including changes to a running host. */
    typedef BOOL (WINAPI *QueryPolicy)(HANDLE, PROCESS_MITIGATION_POLICY,
                                      PVOID, SIZE_T);
    QueryPolicy query = (QueryPolicy)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                   "GetProcessMitigationPolicy");
    PROCESS_MITIGATION_DYNAMIC_CODE_POLICY policy = { 0 };
    if (query && query(GetCurrentProcess(), ProcessDynamicCodePolicy,
                       &policy, sizeof(policy)) && policy.ProhibitDynamicCode)
        return false;
#endif

    if (!(code_cache_pool = os_mmap(NULL, code_cache_size, map_prot, map_flags,
                                    os_get_invalid_handle()))) {
        return false;
    }

    if (!(code_cache_pool_allocator =
              mem_allocator_create(code_cache_pool, code_cache_size))) {
        os_munmap(code_cache_pool, code_cache_size);
        code_cache_pool = NULL;
        return false;
    }

    code_cache_pool_size = code_cache_size;
    writable = true;
    return true;
}

/* VSFilterMod: makes the compiled code ready to run, or to be written again */
bool
jit_code_cache_run(bool run)
{
    DWORD was;
    if (!code_cache_pool
        || !VirtualProtect(code_cache_pool, code_cache_pool_size,
                           run ? PAGE_EXECUTE_READ : PAGE_READWRITE, &was))
        return false;
    writable = !run;
    return !run || FlushInstructionCache(GetCurrentProcess(), code_cache_pool,
                                         code_cache_pool_size);
}

void
jit_code_cache_destroy()
{
    if (!code_cache_pool)
        return;
    if (writable)
        mem_allocator_destroy(code_cache_pool_allocator);
    os_munmap(code_cache_pool, code_cache_pool_size);
    code_cache_pool = NULL;
    code_cache_pool_allocator = NULL;
    code_cache_pool_size = 0;
    writable = false;
}

void *
jit_code_cache_alloc(uint32 size)
{
    return writable ? mem_allocator_malloc(code_cache_pool_allocator, size) : NULL;
}

void
jit_code_cache_free(void *ptr)
{
    /* On a failed transition back to RW, leave the block in the pool
       until teardown instead of writing allocator metadata to RX pages. */
    if (ptr && writable)
        mem_allocator_free(code_cache_pool_allocator, ptr);
}

bool
jit_pass_register_jitted_code(JitCompContext *cc)
{
    WASMModuleInstance *instance;
    WASMModule *module = cc->cur_wasm_module;
    WASMFunction *func = cc->cur_wasm_func;
    uint32 jit_func_idx = cc->cur_wasm_func_idx - module->import_function_count;

#if WASM_ENABLE_FAST_JIT != 0 && WASM_ENABLE_JIT != 0 \
    && WASM_ENABLE_LAZY_JIT != 0
    os_mutex_lock(&module->instance_list_lock);
#endif

    module->fast_jit_func_ptrs[jit_func_idx] = func->fast_jit_jitted_code =
        cc->jitted_addr_begin;

#if WASM_ENABLE_FAST_JIT != 0 && WASM_ENABLE_JIT != 0 \
    && WASM_ENABLE_LAZY_JIT != 0
    instance = module->instance_list;
    while (instance) {
        if (instance->e->running_mode == Mode_Fast_JIT)
            instance->fast_jit_func_ptrs[jit_func_idx] = cc->jitted_addr_begin;
        instance = instance->e->next;
    }

    os_mutex_unlock(&module->instance_list_lock);
#else
    (void)instance;
#endif
    return true;
}
