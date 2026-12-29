#pragma once
#include "../Utf8.h"
#include "../Encoding.h"

// Only the operations the in-memory ASS reader and renderer use. Inputs are
// decoded before parsing, including text inside packed Dialogue lines.
template<class C> class SubtitleString
{
    using String = std::basic_string<C>;
    String value;
    static int position(size_t p) { return p==String::npos ? -1 : (int)p; }
    static C lower(C c) { return C(towlower(c)); }
    static const C* arg(const SubtitleString& s) { return s; }
    template<class A> static A arg(A a) { return a; }
public:
    SubtitleString() = default;
    SubtitleString(const C* s) : value(s) {}
    SubtitleString(const C* s,int n) : value(s, n<0 ? 0 : n) {}
    SubtitleString(String s) : value(std::move(s)) {}
    template<class T, typename = std::enable_if_t<!std::is_same_v<C,T>>>
    explicit SubtitleString(const T* s) : SubtitleString(SubtitleString<T>(s)) {}
    explicit SubtitleString(C c) : value(1,c) {}
    template<class T> explicit SubtitleString(const SubtitleString<T>& s)
    {
        if constexpr(std::is_same_v<C,char>) value = vsfm::Utf8String(s, s.GetLength());
        else vsfm::FromUtf8(s, s.GetLength(), value);
    }
    const C* GetString() const { return value.c_str(); }
    operator const C*() const { return GetString(); }
    template<class I> C operator[](I i) const { return value[i]; }
    C GetAt(int i) const { return value[i]; }
    void SetAt(int i,C c) { value.at(i)=c; }
    void Preallocate(int n) { if(n>0) value.reserve(n); }
    void Append(const C* p,int n) { if(n>0) value.append(p,n); }
    SubtitleString& MakeUpper() { for(auto& c:value) c=C(towupper(c)); return *this; }
    friend SubtitleString operator+(SubtitleString s,C c) { s+=c; return s; }
    int GetLength() const { return (int)value.size(); }
    bool IsEmpty() const { return value.empty(); }
    void Empty() { value.clear(); }
    int Find(C c,int start=0) const { return position(value.find(c,start)); }
    int Find(const C* sub,int start=0) const { return position(value.find(sub,start)); }
    int ReverseFind(C c) const { return position(value.rfind(c)); }
    SubtitleString Left(int n) const { return value.substr(0, std::max(n,0)); }
    SubtitleString Right(int n) const { return Mid(GetLength()-std::max(n,0)); }
    SubtitleString Mid(int i,int n=INT_MAX) const
    {
        return value.substr(std::clamp(i,0,GetLength()), std::max(n,0));
    }
    void Truncate(int n) { if(n>=0 && n<GetLength()) value.resize(n); }
    void Delete(int i,int n=1) { if(i>=0 && i<GetLength() && n>0) value.erase(i,n); }
    int Remove(C c)
    {
        int old = GetLength();
        value.erase(std::remove(value.begin(),value.end(),c),value.end());
        return old-GetLength();
    }
    void Replace(const C* from,const C* to)
    {
        const size_t a=std::char_traits<C>::length(from), b=std::char_traits<C>::length(to);
        if(!a) return;
        size_t p=0;
        while((p=value.find(from,p))!=String::npos) { value.replace(p,a,to); p+=b; }
    }
    SubtitleString& TrimLeft(C c)
    {
        value.erase(0,value.find_first_not_of(c));
        return *this;
    }
    SubtitleString& TrimLeft()
    {
        size_t p=0;
        while(p<value.size() && iswspace(value[p])) ++p;
        value.erase(0,p);
        return *this;
    }
    SubtitleString& Trim()
    {
        while(!value.empty() && iswspace(value.back())) value.pop_back();
        return TrimLeft();
    }
    SubtitleString& Trim(const C* set)
    {
        value.erase(value.find_last_not_of(set)+1);
        value.erase(0,value.find_first_not_of(set));
        return *this;
    }
    SubtitleString SpanIncluding(const C* set) const { return value.substr(0,value.find_first_not_of(set)); }
    SubtitleString& MakeLower() { for(auto& c:value) c=lower(c); return *this; }
    int CompareNoCase(const C* s) const
    {
        for(C c : value)
        {
            int d=lower(c)-lower(*s++);
            if(d) return d;
        }
        return -int(lower(*s));
    }
    template<class... Args> void Format(const wchar_t* fmt, const Args&... args)
    {
        std::wstring pattern(fmt);
#ifndef _WIN32
        for(size_t k=0; (k=pattern.find(L"%s",k))!=String::npos; k+=3)
            pattern.replace(k,2,L"%ls");
#endif
        std::vector<wchar_t> buffer(256);
        for(;;)
        {
            int n=swprintf(buffer.data(),buffer.size(),pattern.c_str(),arg(args)...);
            if(n>=0 && (size_t)n<buffer.size()) { value.assign(buffer.data(),n); return; }
            if(buffer.size()>=(1u<<22)) throw std::length_error("formatted message");
            buffer.resize(buffer.size()*2);
        }
    }
    SubtitleString& operator+=(const SubtitleString& s) { value+=s.value; return *this; }
    SubtitleString& operator+=(const C* s) { value+=s; return *this; }
    SubtitleString& operator+=(C c) { value+=c; return *this; }
    friend SubtitleString operator+(SubtitleString s,const SubtitleString& t) { s+=t; return s; }
    friend SubtitleString operator+(SubtitleString s,const C* t) { s+=t; return s; }
    friend SubtitleString operator+(const C* s,const SubtitleString& t) { return s+t.value; }
    friend bool operator<(const SubtitleString& a,const SubtitleString& b) { return a.value<b.value; }
    friend bool operator==(const SubtitleString& a,const SubtitleString& b) { return a.value==b.value; }
    friend bool operator==(const SubtitleString& a,const C* b) { return a.value==b; }
    friend bool operator==(const C* a,const SubtitleString& b) { return a==b.value; }
    friend bool operator!=(const SubtitleString& a,const SubtitleString& b) { return !(a==b); }
    friend bool operator!=(const SubtitleString& a,C c) { return a.GetLength()!=1 || a[0]!=c; }
    friend bool operator!=(const SubtitleString& a,const C* b) { return !(a==b); }
    friend bool operator!=(const C* a,const SubtitleString& b) { return !(a==b); }
};
using CStringW=SubtitleString<wchar_t>;
using CStringA=SubtitleString<char>;
using CString=CStringW;
inline CStringA CW2A(const CStringW& s,int) { return CStringA(s); }
inline CStringW CA2T(const char* s) { return CStringW(CStringA(s)); }

#ifndef _WIN32
constexpr int CP_UTF8=65001;
#endif
enum exttype { EXTSSA, EXTASS };
class CTextFile
{
    const std::wstring& text;
    size_t offset=0;
    bool unicode;
public:
    enum enc { ASCII, UTF8 };
    explicit CTextFile(const std::wstring& data,bool utf=true) : text(data), unicode(utf)
    {
        if(!text.empty() && text[0]==0xfeff) ++offset;
    }
    bool ReadString(CString& line)
    {
        if(offset>=text.size()) return false;
        size_t end=text.find_first_of(L"\r\n",offset);
        if(end==std::wstring::npos) end=text.size();
        line=CString(text.data()+offset,(int)(end-offset));
        offset=end;
        if(offset<text.size() && text[offset]==L'\r') ++offset;
        if(offset<text.size() && text[offset]==L'\n') ++offset;
        return true;
    }
    bool IsUnicode() const { return unicode; }
    size_t GetPosition() const { return offset; }
    void Seek(size_t p,int) { offset=p; }
    CString Text(const CString& s,DWORD page) const
    {
        return unicode ? s : CString(vsfm::LegacyText(s,s.GetLength(),page));
    }
};
