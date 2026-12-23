#pragma once

// What VSFilterMod needs of WAMR beyond wasm_export.h. The copy of WAMR here (2.4.6, with the parts of asmjit that it
// needs) has these changes, each marked with "VSFilterMod" or "_WIN32":
// - Fast JIT works on Windows (jit_codegen_x86_64.cpp)
// - compiled code is written first and only then made ready to run; the memory is never both (jit_codecache.c)
// - all functions are compiled when a module is loaded, without threads (wasm_loader.c)
// - nothing is printed, and sockets are gone (platform_init.c, win_memmap.c)
// - a module cannot call functions of the program (vsfm_wamr.c)

#ifndef WASM_RUNTIME_API_EXTERN
#define WASM_RUNTIME_API_EXTERN // it is part of the filter, which does not hand it on
#endif
#include "../core/iwasm/include/wasm_export.h"

#ifdef __cplusplus
extern "C" {
#endif

// starts WAMR. 0: it does not start, 1: modules are interpreted, 2: they are compiled
int vsfm_wamr_start(void);
void vsfm_wamr_stop(void);
// before and after modules are loaded or thrown away; no module may run meanwhile
void vsfm_wamr_write(void);
bool vsfm_wamr_run(void);
// whether every function of the module is compiled
bool vsfm_wamr_compiled(wasm_module_t module);
// an instance's memory and its globals, which are all that it can change
unsigned char* vsfm_wamr_memory(wasm_module_inst_t inst, unsigned* size);
unsigned char* vsfm_wamr_globals(wasm_module_inst_t inst, unsigned* size);

#ifdef __cplusplus
}
#endif
