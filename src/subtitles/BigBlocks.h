#pragma once

#include <windows.h>
#include <stdlib.h>
#include <vector>

// Big working buffers (from 256 KB) are kept for a while when let go, up to 128 MB in all, and handed out again: a
// fresh block of megabytes is faulted in page by page as it is first written, and given back to the system page by
// page when freed. BigAlloc(n) gives a block of at least n bytes, not cleared; BigFree takes back what BigAlloc gave.
// A block left unused for 5 seconds is freed.
namespace vsfm
{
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

    // before each block: its size (0 for a small one, not kept) and when it was let go
    const size_t kBigMin = (size_t)256 << 10, kBigIdleMax = (size_t)128 << 20, kBigHead = 64;
    const ULONGLONG kBigIdleMs = 5000;
    inline size_t& BigCap(char* b) { return *(size_t*)(b - kBigHead); }
    inline ULONGLONG& BigSince(char* b) { return *(ULONGLONG*)(b - kBigHead + 8); }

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
            char* p = (char*)malloc(n + kBigHead);
            if(!p) return nullptr;
            *(size_t*)p = 0;
            return p + kBigHead;
        }
        BigBlockPool& P = BigBlocks();
        char* got = nullptr;
        std::vector<char*> drop;
        AcquireSRWLockExclusive(&P.lock);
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
        ReleaseSRWLockExclusive(&P.lock);
        for(char* b : drop) free(b - kBigHead);
        if(got) return got;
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
            free(b - kBigHead);
            return;
        }
        BigBlockPool& P = BigBlocks();
        std::vector<char*> drop;
        drop.reserve(4);
        const ULONGLONG now = GetTickCount64();
        BigSince(b) = now;
        AcquireSRWLockExclusive(&P.lock);
        P.blocks.push_back(b);
        P.idle += cap;
        BigTrim(P, drop, now);
        ReleaseSRWLockExclusive(&P.lock);
        for(char* d : drop) free(d - kBigHead);
    }
}
