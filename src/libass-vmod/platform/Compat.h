#pragma once

// Internal types used by the shared subtitle code. The public C interface has
// no dependency on the host window system, packing rules or wchar_t size.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <climits>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <type_traits>
#include <utility>
#include <cstdlib>
#include <cstdio>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tchar.h>
#else
#include <shared_mutex>
using BYTE = unsigned char;
using WORD = uint16_t;
using DWORD = uint32_t;
using UINT = uint32_t;
using INT = int32_t;
using LONG = int32_t;
using LONG64 = long long;
using LONGLONG = long long;
using ULONGLONG = unsigned long long;
using COLORREF = DWORD;
constexpr COLORREF RGB(unsigned r, unsigned g, unsigned b)
{
    return (r & 255u) | ((g & 255u) << 8) | ((b & 255u) << 16);
}
using LCID = DWORD;
using HRESULT = int32_t;
using BOOL = int;
using WCHAR = wchar_t;
using TCHAR = wchar_t;
using LPCWSTR = const wchar_t*;
using LPCTSTR = LPCWSTR;
using LPCSTR = const char*;
using LPWSTR = wchar_t*;
using LPTSTR = wchar_t*;
using PVOID = void*;
#define _stscanf swscanf
#define _istspace iswspace
#define _istdigit iswdigit
#define _istupper iswupper
#define _tcsnicmp wcsncasecmp
#define wcsnicmp wcsncasecmp
#define _I64_MAX LLONG_MAX
inline void OutputDebugStringA(const char*) {}
inline int MulDiv(int a,int b,int c)
{
    const long long n=static_cast<long long>(a)*b;
    return (int)((n+(n<0?-c:c)/2)/c);
}
inline void _BitScanForward(unsigned long* out,unsigned long x) { *out=__builtin_ctzl(x); }
inline void _BitScanReverse(unsigned long* out,unsigned long x) { *out=sizeof(x)*8-1-__builtin_clzl(x); }
struct POINT { LONG x, y; };
struct SIZE { LONG cx, cy; };
struct RECT { LONG left, top, right, bottom; };
constexpr HRESULT S_OK = 0, S_FALSE = 1, E_FAIL = -2147467259, E_OUTOFMEMORY = -2147024882;
constexpr BYTE PT_MOVETO = 6, PT_LINETO = 2, PT_BEZIERTO = 4, PT_CLOSEFIGURE = 1;
constexpr int DEFAULT_CHARSET = 1, ANSI_CHARSET = 0, FW_NORMAL = 400, FW_BOLD = 700;
constexpr int TRUE = 1, FALSE = 0, MAXLONG = INT32_MAX;
#define _T(x) L##x
#define TEXT(x) L##x
#define _tcschr wcschr
#define _tcstol wcstol
#define _wcsnicmp wcsncasecmp
#define _wtoi(s) ((int)wcstol((s), nullptr, 10))
#define _wtof(s) wcstod((s), nullptr)
#define _countof(x) (sizeof(x)/sizeof((x)[0]))
#define __int64 long long
#define __forceinline inline
#define __declspec(x) VMOD_DECL_##x
#define VMOD_DECL_align(n) __attribute__((aligned(n)))
#define VMOD_DECL_noinline __attribute__((noinline))
#define __cdecl
#define SRWLOCK_INIT {}
using SRWLOCK = std::shared_mutex;
using PSRWLOCK = SRWLOCK*;
inline void InitializeSRWLock(PSRWLOCK) {}
inline void AcquireSRWLockShared(PSRWLOCK p) { p->lock_shared(); }
inline void AcquireSRWLockExclusive(PSRWLOCK p) { p->lock(); }
inline bool TryAcquireSRWLockExclusive(PSRWLOCK p) { return p->try_lock(); }
inline void ReleaseSRWLockShared(PSRWLOCK p) { p->unlock_shared(); }
inline void ReleaseSRWLockExclusive(PSRWLOCK p) { p->unlock(); }
inline ULONGLONG GetTickCount64()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
inline LONG64 InterlockedExchangeAdd64(volatile LONG64* p, LONG64 n) { return __atomic_fetch_add(p, n, __ATOMIC_SEQ_CST); }
inline LONG InterlockedExchangeAdd(volatile LONG* p, LONG n) { return __atomic_fetch_add(p, n, __ATOMIC_SEQ_CST); }
inline LONG InterlockedOr(volatile LONG* p, LONG n) { return __atomic_fetch_or(p, n, __ATOMIC_SEQ_CST); }
inline LONG InterlockedIncrement(volatile LONG* p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
inline LONG InterlockedDecrement(volatile LONG* p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
inline void* InterlockedCompareExchangePointer(void* volatile* p, void* value, void* expected)
{
    __atomic_compare_exchange_n(p, &expected, value, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}
template<size_t N, class... A> int sprintf_s(char (&s)[N], const char* fmt, A... args)
{
    return snprintf(s, N, fmt, args...);
}
#endif

// The original expressions use Windows min/max with mixed types. Return a
// value so that the caller never holds a reference to a converted temporary.
template<class A, class B> constexpr auto min(A a, B b) { return a < b ? a : b; }
template<class A, class B> constexpr auto max(A a, B b) { return a > b ? a : b; }
using byte = unsigned char;
using REFERENCE_TIME = long long;
using POSITION = void*;
#ifndef STDMETHODIMP
#define STDMETHODIMP HRESULT
#endif
#define DNew new
#define ASSERT(x) ((void)0)
#define countof(x) _countof(x)
#define WToT(x) (x)
#define TToW(x) (x)

struct CSize : SIZE
{
    CSize(int x = 0, int y = 0) : SIZE{x,y} {}
    CSize(SIZE s) : SIZE(s) {}
    bool operator==(SIZE s) const { return cx == s.cx && cy == s.cy; }
    bool operator!=(SIZE s) const { return !(*this == s); }
};
struct CPoint : POINT
{
    CPoint(int x = 0, int y = 0) : POINT{x,y} {}
    CPoint(POINT p) : POINT(p) {}
    void Offset(int dx,int dy) { x+=dx; y+=dy; }
    CPoint operator+(POINT p) const { return {x + p.x, y + p.y}; }
    CPoint operator-(POINT p) const { return {x - p.x, y - p.y}; }
    CPoint operator-() const { return {-x,-y}; }
    CPoint& operator+=(POINT p) { x+=p.x; y+=p.y; return *this; }
    CPoint& operator-=(POINT p) { x-=p.x; y-=p.y; return *this; }
    bool operator==(POINT p) const { return x == p.x && y == p.y; }
    bool operator!=(POINT p) const { return !(*this == p); }
};
struct CRect : RECT
{
    CRect(int l=0, int t=0, int r=0, int b=0) : RECT{l,t,r,b} {}
    CRect(RECT r) : RECT(r) {}
    CRect(POINT p, SIZE s) : RECT{p.x,p.y,p.x+s.cx,p.y+s.cy} {}
    CRect(POINT p, POINT q) : RECT{p.x,p.y,q.x,q.y} {}
    int Width() const { return right - left; }
    int Height() const { return bottom - top; }
    CSize Size() const { return {Width(),Height()}; }
    CPoint TopLeft() const { return {left,top}; }
    CPoint CenterPoint() const { return {(left+right)/2,(top+bottom)/2}; }
    void SetRect(int l,int t,int r,int b) { left=l; top=t; right=r; bottom=b; }
    void SetRectEmpty() { SetRect(0,0,0,0); }
    bool IsRectEmpty() const { return right<=left || bottom<=top; }
    void InflateRect(int dx, int dy) { left-=dx; top-=dy; right+=dx; bottom+=dy; }
    void OffsetRect(int dx, int dy) { left+=dx; top+=dy; right+=dx; bottom+=dy; }
    void OffsetRect(POINT p) { OffsetRect(p.x,p.y); }
    CRect& operator+=(POINT p) { OffsetRect(p); return *this; }
    CRect& operator-=(POINT p) { OffsetRect(-p.x,-p.y); return *this; }
    CRect operator+(RECT r) const { return {left-r.left,top-r.top,right+r.right,bottom+r.bottom}; }
    CRect operator+(POINT p) const { CRect r=*this; return r+=p; }
    CRect operator-(POINT p) const { CRect r=*this; return r-=p; }
    CRect& operator|=(CRect r)
    {
        if(IsRectEmpty()) { *this=r; if(IsRectEmpty()) SetRectEmpty(); }
        else if(!r.IsRectEmpty()) SetRect(min(left,r.left),min(top,r.top),max(right,r.right),max(bottom,r.bottom));
        return *this;
    }
    CRect& operator&=(CRect r)
    {
        SetRect(max(left,r.left),max(top,r.top),min(right,r.right),min(bottom,r.bottom));
        if(IsRectEmpty()) SetRectEmpty();
        return *this;
    }
    CRect operator|(CRect r) const { return r|=*this; }
    CRect operator&(CRect r) const { return r&=*this; }
    bool operator==(RECT r) const { return left==r.left && right==r.right && top==r.top && bottom==r.bottom; }
    bool operator!=(RECT r) const { return !(*this==r); }
};

#ifdef VMOD_CSRI
#include "FrameBackup.h"
#endif

struct SubPicDesc
{
    int type=0, w=0, h=0, bpp=32, pitch=0;
    void* bits=nullptr;
    RECT vidrect{};
#ifdef __EMSCRIPTEN__
    struct Still {
        const uint32_t* original;
        const void* surface;
        int width, height;
    };
    const Still* still=nullptr;
    // Optional destination for an ordinary RGBA region. The
    // painter borrows this slot only for the duration of Render().
    struct Packed
    {
        std::unique_ptr<uint32_t[]>& output;
        size_t& capacity;
        uint32_t* layers;
        bool straight;
        bool atlas=false;
        unsigned maskCaps=0;
        enum { Pending, InPlace, Separate } result=Pending;
        // A previous full region can remain dirty until a batch first
        // needs the transparent surface. A direct opaque fill replaces it.
        const SubPicDesc* dirty=nullptr;
        void Clear(bool serial=false);

        uint32_t* Reserve(size_t count)
        {
            if(count>4*1024*1024) return nullptr;
            if(capacity<count)
            {
                const size_t n=(count+65535)&~size_t(65535);
                auto* next=new(std::nothrow) uint32_t[n];
                if(!next) return nullptr;
                output.reset(next);
                capacity=n;
            }
            return output.get();
        }
    };
    Packed* packed=nullptr;
#endif
#ifdef VMOD_CSRI
#if defined(_M_X64) && !defined(VMOD_DISABLE_NATIVE_REGION)
#define VMOD_NATIVE_REGION
    // Private region storage only. A full previous region may be cleared
    // just before the first read, or replaced by an opaque first piece.
    struct RegionPass
    {
        uint32_t* frame;
        int width, height;
        bool rgba, straight, dirty=false, ready=false, gradient=false;
        CRect particles, packed;
        uint32_t* result=nullptr;
        void Clear(bool serial=false);
        void Convert(int first, int last, int stride=0) const;
        void PackReference();
        struct Interval { int left, right; };
        std::vector<Interval> intervals;
        uint32_t underlay=0;
        void Touch(const RECT& area);
        void Materialize();
        void FinishUnderlay();
    };
    RegionPass* regionPass=nullptr;
    // A full CPU overlay may borrow this queue until SDK validation.
    // The caller's pixels are never exposed to the scene or its effects.
    PlainBatch* overlayBatch=nullptr;
#endif
    vmod::FrameBackup* backup=nullptr;
    void Preserve(const RECT& area) const
    {
        if(backup) backup->Save(bits,area);
#if defined(VMOD_NATIVE_REGION) && defined(VMOD_BUILD)
        if(regionPass && regionPass->frame==bits && !regionPass->intervals.empty())
            regionPass->Touch(area);
#endif
    }
#endif
};

#include "Collections.h"
#include "SubtitleString.h"
