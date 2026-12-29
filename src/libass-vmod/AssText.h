#pragma once
#include <map>
#include <string>
#include <tuple>
#include <vector>
#include "../subtitles/STS.h"

struct ass_library;
struct VmodShaper;

namespace vsfm {

struct AssPath
{
    struct Cluster { int index; size_t begin, end; };
    std::vector<Cluster> clusters;
    std::vector<POINT> points;
    std::vector<BYTE> types;
    int width = 0, ascent = 0, descent = 0;
    bool Copy(BYTE*& flags, POINT*& pts, size_t& n) const;
};

// Per script. The cache must never return glyphs from a different set of
// attachments, even if two MKV tracks use the same family name.
class AssText
{
    using Key = std::tuple<std::wstring, std::wstring, double, double, int, int, int, int, int>;
    // Paint workers can request a merged run while another worker purges
    // the cache. Keep each returned path alive until its caller is done.
    SRWLOCK shapeLock = SRWLOCK_INIT;
    std::map<Key, std::shared_ptr<const AssPath>> paths;
    size_t bytes = 0;
    ass_library* library = nullptr;
    VmodShaper* renderer = nullptr;
    bool ready = false;
    const CSimpleTextSubtitle& owner;
#ifdef _WIN32
    using HostKey = std::tuple<std::wstring, int, bool, int>;
    std::map<HostKey, std::string> hostFonts;
    bool hostFallback = false;
    size_t hostBytes = 0;
    void TryHostFont(const wchar_t* family, const STSStyle& style, std::string& name);
#endif

    void Start(const CSimpleTextSubtitle& script);
public:
    explicit AssText(const CSimpleTextSubtitle& script) : owner(script) {}
    ~AssText();
    AssText(const AssText&) = delete;
    AssText& operator=(const AssText&) = delete;
    bool missing = false;
    void Begin();
    void Clear();
    std::shared_ptr<const AssPath> Shape(const STSStyle& style, const CStringW& text, bool splitRules = false);
};

} // namespace vsfm
