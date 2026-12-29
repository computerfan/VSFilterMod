#pragma once

#ifdef VMOD_PORTABLE
#include "../libass-vmod/platform/Compat.h"
#else
#include <windows.h>
#endif
#include <stdlib.h>
#include <vector>

// Big working buffers (from 256 KB) are kept for a while when let go, up to 128 MB in all, and handed out again: a
// fresh block of megabytes is faulted in page by page as it is first written, and given back to the system page by
// page when freed. BigAlloc(n) gives a block of at least n bytes, not cleared; BigFree takes back what BigAlloc gave.
// A block left unused for 5 seconds is freed. Smaller blocks are kept by the thread that lets them go, two at most:
// between 16 KB and 256 KB the heap serves every thread under one lock, and the threads that render ask for such
// blocks over and over.
namespace vsfm
{
    // a lock held to the end of its block, however that is left: running out of memory within one must not keep it
    struct Held
    {
        SRWLOCK& l;
        explicit Held(SRWLOCK& k) : l(k) { AcquireSRWLockExclusive(&l); }
        ~Held() { ReleaseSRWLockExclusive(&l); }
    };
    struct HeldShared
    {
        SRWLOCK& l;
        explicit HeldShared(SRWLOCK& k) : l(k) { AcquireSRWLockShared(&l); }
        ~HeldShared() { ReleaseSRWLockShared(&l); }
    };

    struct SmallBlocks
    {
        enum { N = 2 };
        char* b[N];
        int n;
        SmallBlocks() : n(0) {}
        ~SmallBlocks() { while(n > 0) free(b[--n] - 64); }
    };

    inline SmallBlocks& SmallKept()
    {
        static thread_local SmallBlocks kept;
        return kept;
    }

    struct BigBlockPool
    {
        SRWLOCK lock;
        std::vector<char*> blocks; // idle, the oldest first
        size_t idle;
        BigBlockPool() : idle(0) { InitializeSRWLock(&lock); }
    };

    inline BigBlockPool& BigBlocks()
    {
        static BigBlockPool pool;
        return pool;
    }

    // before each block: its size (0 for a small one, not kept in the pool), when it was let go, and a small one's size
    const size_t kBigMin = (size_t)256 << 10, kBigIdleMax = (size_t)128 << 20, kBigHead = 64;
    const ULONGLONG kBigIdleMs = 5000;
    inline size_t& BigCap(char* b) { return *(size_t*)(b - kBigHead); }
    inline ULONGLONG& BigSince(char* b) { return *(ULONGLONG*)(b - kBigHead + 8); }
    inline size_t& SmallCap(char* b) { return *(size_t*)(b - kBigHead + 16); }

    // (the pool's lock held) the blocks to free: the ones idle too long, then the oldest while there are too many
    inline void BigTrim(BigBlockPool& P, std::vector<char*>& drop, ULONGLONG now)
    {
        size_t k = 0;
        while(k < P.blocks.size() && (P.idle > kBigIdleMax || now - BigSince(P.blocks[k]) > kBigIdleMs))
        {
            P.idle -= BigCap(P.blocks[k]);
            drop.push_back(P.blocks[k++]);
        }
        P.blocks.erase(P.blocks.begin(), P.blocks.begin() + k);
    }

    inline void* BigAlloc(size_t n)
    {
        if(n < kBigMin)
        {
            // the smallest kept block that holds n, else a new one rounded up to 16 KB
            SmallBlocks& S = SmallKept();
            int bi = -1;
            for(int i = 0; i < S.n; i++)
                if(SmallCap(S.b[i]) >= n && (bi < 0 || SmallCap(S.b[i]) < SmallCap(S.b[bi]))) bi = i;
            if(bi >= 0)
            {
                char* got = S.b[bi];
                S.b[bi] = S.b[--S.n];
                return got;
            }
            const size_t r16 = (n + 0x3fff) & ~(size_t)0x3fff;
            const size_t cap = n <= ((size_t)16 << 10) ? n : (r16 < kBigMin ? r16 : kBigMin);
            char* p = (char*)malloc(cap + kBigHead);
            if(!p) return nullptr;
            *(size_t*)p = 0;
            *(size_t*)(p + 16) = cap;
            return p + kBigHead;
        }
        BigBlockPool& P = BigBlocks();
        char* got = nullptr;
        std::vector<char*> drop;
        {
        Held held(P.lock);
        BigTrim(P, drop, GetTickCount64());
        // the smallest idle block that holds n and is not more than twice n
        size_t best = (size_t)-1;
        int bi = -1;
        for(int i = 0; i < (int)P.blocks.size(); i++)
        {
            const size_t c = BigCap(P.blocks[i]);
            if(c >= n && c / 2 <= n && c < best) { best = c; bi = i; }
        }
        if(bi >= 0)
        {
            got = P.blocks[bi];
            P.blocks.erase(P.blocks.begin() + bi);
            P.idle -= best;
        }
        }
        for(char* b : drop) free(b - kBigHead);
        if(got) return got;
        if(n > ((size_t)-1) / 2) return nullptr; // rounded up, it would wrap round
        const size_t cap = (n + 0xffff) & ~(size_t)0xffff;
        char* p = (char*)malloc(cap + kBigHead);
        if(!p) return nullptr;
        *(size_t*)p = cap;
        return p + kBigHead;
    }

    inline void BigFree(void* block)
    {
        if(!block) return;
        char* b = (char*)block;
        const size_t cap = BigCap(b);
        if(!cap)
        {
            // kept by this thread in place of its smallest, if it is bigger
            SmallBlocks& S = SmallKept();
            if(S.n < SmallBlocks::N)
            {
                S.b[S.n++] = b;
                return;
            }
            int si = 0;
            for(int i = 1; i < S.n; i++) if(SmallCap(S.b[i]) < SmallCap(S.b[si])) si = i;
            if(SmallCap(S.b[si]) < SmallCap(b)) std::swap(S.b[si], b);
            free(b - kBigHead);
            return;
        }
        BigBlockPool& P = BigBlocks();
        std::vector<char*> drop;
        bool kept = false;
        try
        {
            drop.reserve(4);
            const ULONGLONG now = GetTickCount64();
            BigSince(b) = now;
            Held held(P.lock);
            P.blocks.push_back(b);
            kept = true;
            P.idle += cap;
            BigTrim(P, drop, now);
        }
        catch(...) {} // (no memory for the lists; destructors call this, so nothing may leave it)
        if(!kept) free(b - kBigHead);
        for(char* d : drop) free(d - kBigHead);
    }

    // gives a block back at the end of a scope, also when that is left because something else got no memory
    struct BigHeld
    {
        void* const p;
        ~BigHeld() { BigFree(p); }
    };

    // gives every idle block back to the system, which has refused memory. False: there is none (or another thread is
    // busy with them; this one may be on its way through BigFree)
    inline bool BigGiveBack()
    {
        BigBlockPool& P = BigBlocks();
        if(!TryAcquireSRWLockExclusive(&P.lock)) return false;
        std::vector<char*> drop;
        drop.swap(P.blocks);
        P.idle = 0;
        ReleaseSRWLockExclusive(&P.lock);
        for(char* b : drop) free(b - kBigHead);
        return !drop.empty();
    }
}
