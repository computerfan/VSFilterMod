#include "stdafx.h"
#include "PackedLines.h"
#include "Limits.h"
#include <zlib.h>
#define XZ_USE_CRC64 // (as the library is built: xz.vcxproj)
#include <xz.h>
#include <zstd.h>
#include <zstd_errors.h>
#include <limits.h>

namespace vsfm
{
    namespace pack
    {
        static const wchar_t kTag[] = L"{\\~vmoe~pack(";
        static const size_t kTagLen = sizeof(kTag) / sizeof(kTag[0]) - 1;

        bool Is(const wchar_t* text, size_t len)
        {
            return len > kTagLen && !wcsncmp(text, kTag, kTagLen);
        }

        // The 85 letters the data is written with: those of RFC 1924 with [ ] . / for ( ) { }. None of them ends an
        // argument, a tag or a block, so every renderer passes over the data whole.
        static const char kLetters[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz!#$%&[]*+-;<=>?@^_`.|/~";

        static const struct Digits
        {
            signed char of[128];
            Digits()
            {
                memset(of, -1, sizeof(of));
                for(int i = 0; i < 85; i++) of[(unsigned char)kLetters[i]] = (signed char)i;
            }
        } kDigits;

        // Letters to bytes: five letters are four bytes, as one number to the base 85 with the first byte highest. A
        // last group of 2, 3 or 4 letters is 1, 2 or 3 bytes. False for a letter that is none of the 85, and for a
        // group that no bytes give.
        static bool Bytes(const wchar_t* p, const wchar_t* e, std::string& out)
        {
            const size_t n = e - p, whole = n / 5, rest = n % 5;
            if(rest == 1) return false;
            out.resize(whole * 4 + (rest ? rest - 1 : 0));
            if(out.empty()) return true;
            unsigned char* o = (unsigned char*)&out[0];
            for(size_t g = 0; g < whole + (rest ? 1 : 0); g++, p += 5)
            {
                const size_t have = g < whole ? 5 : rest;
                unsigned long long v = 0;
                for(size_t k = 0; k < 5; k++)
                {
                    int d = 84;
                    if(k < have && (p[k] >= 128 || (d = kDigits.of[p[k]]) < 0)) return false;
                    v = v * 85 + d;
                }
                if(v > 0xFFFFFFFFULL) return false;
                for(size_t k = 0; k + 1 < have; k++) *o++ = (unsigned char)(v >> (24 - 8 * k));
            }
            return true;
        }

        // The three methods. Each opens data that must give exactly the bytes of out, with nothing behind it, and
        // writes straight into out, which is as large as the line says its piece is: none of them is asked for a
        // buffer of its own, whatever window or dictionary the data names.

        // zlib: a zlib stream (RFC 1950)
        static Result Inflate(const std::string& data, std::string& out)
        {
            if(data.size() > UINT_MAX || out.size() > UINT_MAX) return kDamaged;
            Bytef none = 0;
            z_stream s;
            memset(&s, 0, sizeof(s));
            const int made = inflateInit(&s);
            if(made != Z_OK) return made == Z_MEM_ERROR ? kNoMemory : kDamaged;
            s.next_in = (Bytef*)data.data();
            s.avail_in = (uInt)data.size();
            s.next_out = out.empty() ? &none : (Bytef*)&out[0];
            s.avail_out = (uInt)out.size();
            const int r = inflate(&s, Z_FINISH);
            const bool ok = r == Z_STREAM_END && !s.avail_out && !s.avail_in;
            inflateEnd(&s);
            return ok ? kOpened : r == Z_MEM_ERROR ? kNoMemory : kDamaged;
        }

        // zstd: one Zstandard frame (RFC 8878), not one to be skipped, and without a dictionary: the decoder has
        // none, and refuses a frame that names one
        static Result Unzstd(const std::string& data, std::string& out)
        {
            const unsigned char* in = (const unsigned char*)data.data();
            if(data.size() < 4 || (in[0] | in[1] << 8 | in[2] << 16 | (unsigned)in[3] << 24) != ZSTD_MAGICNUMBER) return kDamaged;
            if(ZSTD_findFrameCompressedSize(in, data.size()) != data.size()) return kDamaged; // (an error is no size)
            char none = 0;
            const size_t r = ZSTD_decompress(out.empty() ? &none : &out[0], out.size(), in, data.size());
            if(ZSTD_isError(r)) return ZSTD_getErrorCode(r) == ZSTD_error_memory_allocation ? kNoMemory : kDamaged;
            return r == out.size() ? kOpened : kDamaged;
        }

        // xz: one .xz stream, its blocks packed with LZMA2 alone and checked by CRC32, CRC64 or nothing. The decoder
        // (XZ Embedded) uses out as its dictionary.
        static const struct XzTables
        {
            XzTables()
            {
                xz_crc32_init();
                xz_crc64_init();
            }
        } kXzTables;

        static Result Unxz(const std::string& data, std::string& out)
        {
            xz_dec* s = xz_dec_init(XZ_SINGLE, 0);
            if(!s) return kNoMemory;
            uint8_t none = 0;
            xz_buf b;
            b.in = (const uint8_t*)data.data();
            b.in_pos = 0;
            b.in_size = data.size();
            b.out = out.empty() ? &none : (uint8_t*)&out[0];
            b.out_pos = 0;
            b.out_size = out.size();
            const xz_ret r = xz_dec_run(s, &b);
            xz_dec_end(s);
            if(r == XZ_MEM_ERROR) return kNoMemory;
            return r == XZ_STREAM_END && b.in_pos == b.in_size && b.out_pos == b.out_size ? kOpened : kDamaged;
        }

        static inline bool Blank(wchar_t c) { return c == L' ' || c == L'\t'; }

        Result Open(const wchar_t* text, size_t len, unsigned long long room, std::string& piece, std::string& method)
        {
            piece.clear();
            method.clear();
            if(!Is(text, len)) return kDamaged;
            const wchar_t* p = text + kTagLen, *e = text + len;

            // the method's name
            while(p < e && Blank(*p)) p++;
            for(; p < e && *p != L',' && *p != L')' && !Blank(*p); p++)
                if(method.size() < 24) method += *p > 32 && *p < 127 ? (char)*p : '?';
            while(p < e && Blank(*p)) p++;
            if(p == e || *p++ != L',') return kDamaged;

            // the bytes the piece opens to (one that is past the limit stays past it, however long the number)
            while(p < e && Blank(*p)) p++;
            unsigned long long size = 0;
            const wchar_t* digits = p;
            for(; p < e && *p >= L'0' && *p <= L'9'; p++)
                if(size <= kMostPiece) size = size * 10 + (*p - L'0');
            if(p == digits) return kDamaged;
            while(p < e && Blank(*p)) p++;
            if(p == e || *p++ != L',') return kDamaged;

            // the letters, up to the bracket that closes the tag
            while(p < e && Blank(*p)) p++;
            const wchar_t* data = p;
            while(p < e && *p != L')') p++;
            if(p == e) return kDamaged;
            while(p > data && Blank(p[-1])) p--;

            Result (*open)(const std::string&, std::string&) = method == "zlib" ? Inflate : method == "zstd" ? Unzstd
                                                              : method == "xz" ? Unxz : NULL;
            if(!open) return kNotKnown;
            if(size > kMostPiece) return kTooBig;
            if(size > room) return kNoRoom;

            try
            {
                std::string z;
                if(!Bytes(data, p, z)) return kDamaged;
                if(size > kMostTight * z.size() + kTightRoom) return kTooTight;
                piece.resize((size_t)size);
                const Result r = open(z, piece);
                if(r != kOpened)
                {
                    piece.clear();
                    return r;
                }
            }
            catch(...) // no memory for it
            {
                piece.clear();
                return kNoMemory;
            }
            return kOpened;
        }
    }
}
