# Both execution modes use the same validated, metered made-tag modules.
set(wamr "${SRC}/wamr")
set(core "${wamr}/core")
file(GLOB runtime CONFIGURE_DEPENDS "${core}/iwasm/common/*.c"
     "${core}/shared/mem-alloc/ems/*.c" "${core}/shared/utils/*.c")
if(WIN32)
  set(platform ${core}/shared/platform/windows)
  file(GLOB system_files "${platform}/*.c" "${platform}/*.cpp")
else()
  set(platform ${CMAKE_CURRENT_SOURCE_DIR}/platform)
  set(system_files ${platform}/platform.c)
endif()
add_library(vmod-interpreter STATIC ${runtime} ${system_files} ${wamr}/vsfm/vsfm_wamr.c
  ${core}/shared/mem-alloc/mem_alloc.c ${core}/iwasm/interpreter/wasm_loader.c
  ${core}/iwasm/interpreter/wasm_runtime.c)
target_include_directories(vmod-interpreter PRIVATE ${wamr} ${wamr}/vsfm
  ${core}/iwasm/include ${core}/iwasm/interpreter ${core}/iwasm/common ${core}/iwasm/fast-jit
  ${platform} ${core}/shared/platform/include ${core}/shared/mem-alloc ${core}/shared/utils)
target_compile_definitions(vmod-interpreter PRIVATE WASM_RUNTIME_API_EXTERN=
  HAVE_STRUCT_TIMESPEC BH_MALLOC=wasm_runtime_malloc BH_FREE=wasm_runtime_free
  COMPILING_WASM_RUNTIME_API=1 WASM_DISABLE_HW_BOUND_CHECK=1 WASM_DISABLE_STACK_HW_BOUND_CHECK=1
  WASM_DISABLE_WAKEUP_BLOCKING_OP=1 WASM_ENABLE_AOT_INTRINSICS=0 WASM_ENABLE_BULK_MEMORY=1
  WASM_ENABLE_EXTENDED_CONST_EXPR=0 WASM_ENABLE_INTERP=1 WASM_ENABLE_LAZY_JIT=0
  WASM_ENABLE_MINI_LOADER=0 WASM_ENABLE_MULTI_MODULE=0 WASM_ENABLE_QUICK_AOT_ENTRY=0
  WASM_ENABLE_REF_TYPES=0 WASM_ENABLE_SHARED_MEMORY=0 WASM_ENABLE_SHRUNK_MEMORY=0
  WASM_ENABLE_SIMD=0)

# Match wamr.vcxproj for x64. WAMR Fast JIT requires the classic interpreter
# for its entry trampolines and for modules which cannot be compiled.
include(CMakeDependentOption)
cmake_dependent_option(VMOD_FAST_JIT "Use the optional WAMR Fast JIT for Windows x64" ON
  "MSVC;WIN32;CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL x64" OFF)
if(VMOD_FAST_JIT)
  set(jit "${core}/iwasm/fast-jit")
  file(GLOB jit_sources CONFIGURE_DEPENDS "${wamr}/asmjit/core/*.cpp" "${wamr}/asmjit/x86/*.cpp"
    "${jit}/*.c" "${jit}/fe/*.c")
  target_sources(vmod-interpreter PRIVATE ${jit_sources} ${jit}/cg/x86-64/jit_codegen_x86_64.cpp
    ${core}/iwasm/interpreter/wasm_interp_classic.c)
  target_compile_features(vmod-interpreter PRIVATE cxx_std_20 c_std_11)
  target_compile_definitions(vmod-interpreter PRIVATE VMOD_OPTIONAL_JIT
    WASM_ENABLE_FAST_JIT=1 WASM_ENABLE_FAST_INTERP=0 ASMJIT_STATIC ASMJIT_NO_AARCH32
    ASMJIT_NO_AARCH64 ASMJIT_NO_BUILDER ASMJIT_NO_COMPILER ASMJIT_NO_DEPRECATED
    ASMJIT_NO_INTRINSICS ASMJIT_NO_INTROSPECTION ASMJIT_NO_JIT ASMJIT_NO_LOGGING
    ASMJIT_NO_TEXT ASMJIT_NO_VALIDATION)
else()
  target_sources(vmod-interpreter PRIVATE ${core}/iwasm/interpreter/wasm_interp_fast.c)
  target_compile_definitions(vmod-interpreter PRIVATE WASM_ENABLE_FAST_JIT=0 WASM_ENABLE_FAST_INTERP=1)
endif()
if(WIN32)
  target_compile_definitions(vmod-interpreter PRIVATE BH_PLATFORM_WINDOWS _WINSOCK_DEPRECATED_NO_WARNINGS)
  if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    target_compile_definitions(vmod-interpreter PRIVATE BUILD_TARGET_X86_32)
  elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM|arm")
    target_compile_definitions(vmod-interpreter PRIVATE BUILD_TARGET_AARCH64)
  else()
    target_compile_definitions(vmod-interpreter PRIVATE BUILD_TARGET_X86_64)
  endif()
elseif(EMSCRIPTEN)
  target_compile_definitions(vmod-interpreter PRIVATE BUILD_TARGET_X86_32)
endif()
