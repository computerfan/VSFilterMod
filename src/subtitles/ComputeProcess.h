#pragma once
// The host owns all IPC objects. Only the sibling executable receives the
// handles and the child never inherits unrelated files from the editor.
#include <windows.h>
#include <cstdint>
#include <memory>
#include <new>

namespace vsfm {
namespace gpu {
struct Handle
{
    HANDLE h = nullptr;
    void Reset() { if(h) CloseHandle(h); h = nullptr; }
    ~Handle() { Reset(); }
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

// An explicit per-effect setting (including "cpu") takes precedence.
inline DWORD Preference(const wchar_t* variable, wchar_t (&s)[16])
{
    DWORD n = GetEnvironmentVariableW(variable,s,_countof(s));
    if(!n) n = GetEnvironmentVariableW(L"VSFILTERMOD_GPU_BACKEND",s,_countof(s));
    if(!n)
    {
        wcscpy_s(s, L"auto");
        return 4;
    }
    return n;
}

inline int64_t Now()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

inline bool WorkerPath(const wchar_t* worker, wchar_t (&path)[MAX_PATH])
{
    HMODULE mod = nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&WorkerPath), &mod)) return false;
    DWORD n = GetModuleFileNameW(mod, path, _countof(path));
    if(!n || n >= _countof(path)) return false;
    auto slash = wcsrchr(path, L'\\');
    const size_t length = wcslen(worker)+1;
    if(!slash || slash+1-path+length > _countof(path)) return false;
    memcpy(slash+1, worker, length*sizeof(wchar_t));
    const DWORD attr = GetFileAttributesW(path);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

// Attribute list limits inheritance to the five IPC handles, even when
// running inside an editor that owns inheritable files, pipes and sockets.
inline bool Spawn(const wchar_t* path, HANDLE (&objects)[5], HANDLE& process)
{
    wchar_t cmd[MAX_PATH+160];
    if(swprintf_s(cmd, L"\"%s\" --ipc-v1 %llu %llu %llu %llu %llu", path,
            (uintptr_t)objects[0], (uintptr_t)objects[1], (uintptr_t)objects[2],
            (uintptr_t)objects[3], (uintptr_t)objects[4]) < 0) return false;
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if(!bytes) return false;
    std::unique_ptr<BYTE[]> storage(new(std::nothrow) BYTE[bytes]);
    if(!storage) return false;
    STARTUPINFOEXW si = {};
    si.StartupInfo.cb = sizeof(si);
    si.lpAttributeList = (PPROC_THREAD_ATTRIBUTE_LIST)storage.get();
    if(!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &bytes)) return false;
    PROCESS_INFORMATION pi = {};
    BOOL ok = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                       objects, sizeof(objects), nullptr, nullptr) &&
        CreateProcessW(path, cmd, nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                       nullptr, nullptr, &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if(!ok) return false;
    CloseHandle(pi.hThread);
    process = pi.hProcess;
    return true;
}

template<class Packet>
struct Channel
{
    Handle stop, send, done, mapping, process;
    Packet* hdr = nullptr;
    int64_t launch = 0;

    void Close()
    {
        // No driver waits or background code in this DLL at shutdown.
        if(stop.h) SetEvent(stop.h);
        if(hdr) UnmapViewOfFile(hdr);
        hdr = nullptr;
        mapping.Reset();
        send.Reset(); done.Reset(); stop.Reset(); process.Reset();
    }
    ~Channel() { Close(); }

    bool Open(const wchar_t* worker, DWORD bytes, unsigned version, unsigned requested)
    {
        // DLL-only installations should never allocate the shared frame buffer.
        wchar_t path[MAX_PATH];
        if(!WorkerPath(worker, path)) return false;
        Handle parent;
        if(!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(),
                            &parent.h, SYNCHRONIZE, TRUE, 0)) return false;
        SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
        stop.h = CreateEventW(&sa, TRUE, FALSE, nullptr);
        send.h = CreateEventW(&sa, FALSE, FALSE, nullptr);
        done.h = CreateEventW(&sa, FALSE, FALSE, nullptr);
        mapping.h = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, bytes, nullptr);
        if(!stop.h || !send.h || !done.h || !mapping.h) return false;
        hdr = (Packet*)MapViewOfFile(mapping.h, FILE_MAP_WRITE, 0, 0, bytes);
        if(!hdr) return false;
        hdr->version = version;
        hdr->requested = requested;
        HANDLE all[] = {parent.h, stop.h, send.h, done.h, mapping.h};
        launch = Now();
        const bool ok = Spawn(path, all, process.h);
        for(HANDLE h : all) SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0);
        return ok;
    }
};
}
}
