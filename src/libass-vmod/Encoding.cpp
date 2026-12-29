#include "Encoding.h"
#include "Utf8.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__EMSCRIPTEN__)
#include <emscripten.h>
#elif defined(VMOD_ICONV)
#include <cerrno>
#include <iconv.h>
#endif

namespace vsfm {

static bool utf16(const unsigned char* data, size_t bytes, bool be, std::wstring& out)
{
    if(bytes % 2) return false;
    auto unit=[&](size_t i) { return unsigned(data[i+be]) | (unsigned(data[i+!be]) << 8); };
    for(size_t i=2; i<bytes; i+=2)
    {
        unsigned c=unit(i);
        if(!c || (c>=0xdc00 && c<=0xdfff)) return false;
        if(c>=0xd800 && c<=0xdbff)
        {
            i+=2;
            if(i>=bytes) return false;
            const unsigned low=unit(i);
            if(low<0xdc00 || low>0xdfff) return false;
            if(sizeof(wchar_t)==2)
            {
                out.push_back((wchar_t)c);
                c=low;
            }
            else c=0x10000+((c-0xd800)<<10)+low-0xdc00;
        }
        out.push_back((wchar_t)c);
    }
    return true;
}

bool DecodeFile(const void* data, size_t bytes, bool detect, std::wstring& out, bool& unicode)
{
    out.clear();
    unicode=true;
    const auto* s=static_cast<const char*>(data);
    const auto* u=static_cast<const unsigned char*>(data);
    if(detect && bytes>=2 && ((u[0]==0xff && u[1]==0xfe) || (u[0]==0xfe && u[1]==0xff)))
        return utf16(u,bytes,u[0]==0xfe,out);
    if(FromUtf8(s,bytes,out)) return true;
    if(!detect || memchr(s,0,bytes)) return false;
    // A partial final character is common while downloading a script.
    size_t end=bytes;
    while(end && bytes-end<3 && (u[end-1]&0xc0)==0x80) --end;
    if(end && u[end-1]>=0xc2 && u[end-1]<=0xf4 &&
       bytes-end<(u[end-1]<0xe0 ? 1u : u[end-1]<0xf0 ? 2u : 3u) &&
       FromUtf8(s,end-1,out))
    {
        out.push_back(0xfffd);
        return true;
    }
    if(bytes>=3 && !memcmp(s,"\xef\xbb\xbf",3))
    {
        // The mark determines UTF-8 even when a broken character occurs.
        out.clear();
        for(size_t i=3; i<bytes;)
        {
            const size_t n=u[i]<128 ? 1 : u[i]<0xe0 ? 2 : u[i]<0xf0 ? 3 : 4;
            std::wstring one;
            if(n<=bytes-i && FromUtf8(s+i,n,one))
            {
                out+=one;
                i+=n;
            }
            else { out.push_back(0xfffd); ++i; }
        }
        return true;
    }
    unicode=false;
    out.assign(u,u+bytes);
    return true;
}

unsigned CodePage(int charset)
{
#ifdef _WIN32
    CHARSETINFO cs{};
    return TranslateCharsetInfo(reinterpret_cast<DWORD*>(static_cast<uintptr_t>(charset)),
                               &cs,TCI_SRCCHARSET) ? cs.ciACP : GetACP();
#else
    switch(charset)
    {
    case 128: return 932;
    case 129: return 949;
    case 130: return 1361;
    case 134: return 936;
    case 136: return 950;
    case 161: return 1253;
    case 162: return 1254;
    case 163: return 1258;
    case 177: return 1255;
    case 178: return 1256;
    case 186: return 1257;
    case 204: return 1251;
    case 222: return 874;
    case 238: return 1250;
    default: return 1252;
    }
#endif
}

bool LeadByte(unsigned page, unsigned char c)
{
#ifdef _WIN32
    return IsDBCSLeadByteEx(page,c)!=0;
#else
    if(page==932) return (c>=0x81 && c<=0x9f) || (c>=0xe0 && c<=0xfc);
    if(page==1361) return (c>=0x84 && c<=0xd3) || (c>=0xd8 && c<=0xde) || (c>=0xe0 && c<=0xf9);
    return (page==936 || page==949 || page==950) && c>=0x81 && c<=0xfe;
#endif
}

#ifdef __EMSCRIPTEN__
EM_JS(int, decode_page, (const char* data, int size, unsigned page, wchar_t* dest), {
    const names={932:'shift_jis', 936:'gbk', 949:'euc-kr', 950:'big5'};
    try {
        const text=new TextDecoder(names[page] || ('windows-'+page)).decode(HEAPU8.subarray(data,data+size));
        let n=0;
        for(const ch of text) {
            if(n>=size) return -1;
            HEAP32[(dest>>>2)+n++]=ch.codePointAt(0);
        }
        return n;
    } catch (e) { return -1; }
});
#endif

std::wstring LegacyText(const wchar_t* s, int n, unsigned page)
{
    if(n<=0) return {};
    if(std::all_of(s,s+n,[](wchar_t c){return c<128;})) return {s,size_t(n)};
    std::string raw(s,s+n);
    std::wstring out;
#ifdef _WIN32
    out.resize(n);
    const int length=MultiByteToWideChar(page,0,raw.data(),n,out.data(),n);
    if(length>0) { out.resize(length); return out; }
#elif defined(__EMSCRIPTEN__)
    static_assert(sizeof(wchar_t)==4,"Wasm strings use UTF-32");
    out.resize(n);
    const int length=decode_page(raw.data(),n,page,out.data());
    if(length>=0) { out.resize(length); return out; }
#elif defined(VMOD_ICONV)
    std::string text(size_t(n)*4,'\0');
    const std::string code="CP"+std::to_string(page);
    auto conv=iconv_open("UTF-8",code.c_str());
    if(conv!=(iconv_t)-1)
    {
        char* in=raw.data(), *p=text.data();
        size_t left=raw.size(), room=text.size();
        while(left && room)
        {
            if(iconv(conv,&in,&left,&p,&room)!=(size_t)-1) break;
            if((errno!=EILSEQ && errno!=EINVAL) || room<3) break;
            // Undefined bytes in the Windows tables are single controls.
            const unsigned char c=*in++;
            --left;
            if(c<128) { *p++=c; --room; }
            else { *p++=(char)(0xc0|(c>>6)); *p++=(char)(0x80|(c&63)); room-=2; }
        }
        iconv_close(conv);
        if(!left && FromUtf8(text.data(),p-text.data(),out)) return out;
    }
#endif
    throw std::invalid_argument("Unsupported subtitle code page");
}

} // namespace vsfm
