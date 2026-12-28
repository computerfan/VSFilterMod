#pragma once
#include <windows.h>
#include <cstdint>
#include <stdexcept>
#include "ShaderIds.h"

namespace vsfm {
namespace gpu {

// No import library or delay-load exception in the host. Never search the
// script directory or change the host's DLL search policy.
struct SystemLibrary
{
    HMODULE module;
#ifdef VSFM_GPU_FAULT_TEST
    static bool missing(const char* condition)
    {
        char fault[48]{};
        DWORD n = GetEnvironmentVariableA("VSFM_TEST_FAULT", fault, sizeof fault);
        return n && n < sizeof fault && !lstrcmpA(fault, condition);
    }
#endif
    explicit SystemLibrary(const wchar_t* file)
    {
#ifdef VSFM_GPU_FAULT_TEST
        if(missing("runtime") || (missing("vulkan-runtime") && !lstrcmpiW(file, L"vulkan-1.dll")))
            file = L"VSFM-missing-graphics-runtime.dll";
#endif
        module = LoadLibraryExW(file, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!module) throw std::runtime_error("graphics runtime unavailable");
    }
    ~SystemLibrary() { FreeLibrary(module); }
    SystemLibrary(const SystemLibrary&) = delete;
    SystemLibrary& operator=(const SystemLibrary&) = delete;

    template<typename T> T get(const char* name) const
    {
#ifdef VSFM_GPU_FAULT_TEST
        if(missing("entry")) name = "VSFM_missing_graphics_entry";
#endif
        auto fn = GetProcAddress(module, name);
        if(!fn) throw std::runtime_error(name);
        return reinterpret_cast<T>(fn);
    }
};

// The compute thread keeps the module referenced until after device teardown.
struct Shader
{
    const void* code = nullptr;
    DWORD bytes = 0;
    explicit Shader(unsigned id)
    {
        HMODULE dll = nullptr;
        if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                              GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(&location), &dll))
        {
            auto res = FindResourceW(dll, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
            if(res)
            {
                bytes = SizeofResource(dll, res);
                auto data = LoadResource(dll, res);
                if(data) code = LockResource(data);
            }
        }
        if(!code || !bytes) throw std::runtime_error("missing compute shader");
    }
private:
    static void location() {}
};

}
}
