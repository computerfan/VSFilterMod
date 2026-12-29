#pragma once

// A hash of what a script gives, for caches that a script fills: SipHash-2-4 with 128 bits out, keyed afresh in each
// process. The key is not known to whoever writes the script, so two inputs that a cache takes for one cannot be
// looked for beforehand.

#include <stddef.h>
#include <string.h>

#if defined(VMOD_PORTABLE) && !defined(_WIN32)
#include <random>
inline int rand_s(unsigned int* value)
{
    *value = std::random_device{}();
    return 0;
}
#else
extern "C" int __cdecl rand_s(unsigned int* value);
#endif

namespace vsfm
{
    struct Key128
    {
        unsigned long long lo, hi;
        bool operator<(const Key128& k) const { return hi != k.hi ? hi < k.hi : lo < k.lo; }
        bool operator==(const Key128& k) const { return lo == k.lo && hi == k.hi; }
    };

    class KeyedHash
    {
    public:
        KeyedHash()
        {
            const unsigned long long* k = Secret();
            v0 = 0x736f6d6570736575ULL ^ k[0];
            v1 = 0x646f72616e646f6dULL ^ k[1] ^ 0xee;
            v2 = 0x6c7967656e657261ULL ^ k[0];
            v3 = 0x7465646279746573ULL ^ k[1];
            n = 0;
            have = 0;
        }
        void Add(const void* data, size_t len)
        {
            const unsigned char* p = (const unsigned char*)data;
            n += len;
            while(len && have)
            {
                part[have++] = *p++, len--;
                if(have == 8) Block(Load(part)), have = 0;
            }
            for(; len >= 8; len -= 8, p += 8) Block(Load(p));
            while(len) part[have++] = *p++, len--;
        }
        // a string with its length, so that strings in a row cannot be read as other strings
        void AddString(const char* s, size_t len)
        {
            const unsigned long long l = len;
            Add(&l, sizeof(l));
            Add(s, len);
        }
        Key128 Done()
        {
            unsigned long long b = (unsigned long long)(n & 0xff) << 56;
            for(int i = 0; i < have; i++) b |= (unsigned long long)part[i] << (8 * i);
            v3 ^= b;
            Round(), Round();
            v0 ^= b;
            v2 ^= 0xee;
            Round(), Round(), Round(), Round();
            Key128 k;
            k.lo = v0 ^ v1 ^ v2 ^ v3;
            v1 ^= 0xdd;
            Round(), Round(), Round(), Round();
            k.hi = v0 ^ v1 ^ v2 ^ v3;
            return k;
        }

        // the process's key: drawn once, from the system's random numbers
        static const unsigned long long* Secret()
        {
            struct Drawn
            {
                unsigned long long k[2];
                Drawn()
                {
                    unsigned int r[4] = {};
                    for(int i = 0; i < 4; i++) rand_s(&r[i]);
                    k[0] = (unsigned long long)r[0] << 32 | r[1];
                    k[1] = (unsigned long long)r[2] << 32 | r[3];
                }
            };
            static const Drawn drawn;
            return drawn.k;
        }

    private:
        unsigned long long v0, v1, v2, v3;
        unsigned long long n;
        unsigned char part[8];
        int have;

        static unsigned long long Load(const unsigned char* p)
        {
            unsigned long long v;
            memcpy(&v, p, 8);
            return v;
        }
        static unsigned long long Rotl(unsigned long long x, int b) { return (x << b) | (x >> (64 - b)); }
        void Round()
        {
            v0 += v1, v1 = Rotl(v1, 13), v1 ^= v0, v0 = Rotl(v0, 32);
            v2 += v3, v3 = Rotl(v3, 16), v3 ^= v2;
            v0 += v3, v3 = Rotl(v3, 21), v3 ^= v0;
            v2 += v1, v1 = Rotl(v1, 17), v1 ^= v2, v2 = Rotl(v2, 32);
        }
        void Block(unsigned long long m)
        {
            v3 ^= m;
            Round(), Round();
            v0 ^= m;
        }

#ifdef VSFM_KEYEDHASH_TEST
    public:
        // the reference's own key, 00 01 ... 0f, for its test vectors
        explicit KeyedHash(const unsigned long long* k)
        {
            v0 = 0x736f6d6570736575ULL ^ k[0];
            v1 = 0x646f72616e646f6dULL ^ k[1] ^ 0xee;
            v2 = 0x6c7967656e657261ULL ^ k[0];
            v3 = 0x7465646279746573ULL ^ k[1];
            n = 0;
            have = 0;
        }
#endif
    };
}
