#pragma once
#include <cstdint>
#include <string>

namespace vsfm {

inline unsigned NextChar(const wchar_t* s, int& at, int n)
{
    unsigned c = s[at++];
    if(c >= 0xd800 && c <= 0xdbff && at < n && s[at] >= 0xdc00 && s[at] <= 0xdfff)
        c = 0x10000 + ((c - 0xd800) << 10) + s[at++] - 0xdc00;
    return c;
}

inline std::string Utf8String(const wchar_t* s, int n)
{
    std::string result;
    for(int i = 0; i < n;)
    {
        unsigned c = NextChar(s, i, n);
        if(c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) c = 0xfffd;
        if(c < 0x80) result += (char)c;
        else
        {
            if(c >= 0x10000)
            {
                result += (char)(0xf0 | (c >> 18));
                result += (char)(0x80 | (c >> 12 & 63));
            }
            else if(c >= 0x800) result += (char)(0xe0 | (c >> 12));
            if(c >= 0x800) result += (char)(0x80 | (c >> 6 & 63));
            else result += (char)(0xc0 | (c >> 6));
            result += (char)(0x80 | (c & 63));
        }
    }
    return result;
}

inline bool FromUtf8(const char* s, size_t n, std::wstring& out)
{
    out.clear();
    for(size_t i = 0; i < n;)
    {
        unsigned c = (unsigned char)s[i++];
        if(!c) return false;
        if(c >= 128)
        {
            if(c < 0xc2 || c > 0xf4) return false;
            const unsigned extra = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
            if(extra > n - i) return false;
            c &= 63 >> extra;
            for(unsigned k = 0; k < extra; k++)
            {
                const unsigned d = (unsigned char)s[i++];
                if((d & 192) != 128) return false;
                c = (c << 6) | (d & 63);
            }
            if((extra == 2 && c < 2048) || (extra == 3 && c < 65536) ||
               c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return false;
        }
        if(sizeof(wchar_t) == 2 && c >= 65536)
        {
            c -= 65536;
            out += (wchar_t)(0xd800 + (c >> 10));
            c = 0xdc00 + (c & 1023);
        }
        out += (wchar_t)c;
    }
    return true;
}

} // namespace vsfm
