// Standalone: cl /nologo /EHsc /std:c++17 /O2 tests\scan_memo.cpp
#include "../src/subtitles/ScanMemo.h"
#include "../src/subtitles/WidenMemo.h"
#include <cstdint>
#include <cstdio>
#include <thread>
#include <atomic>

using Buffer = std::vector<std::pair<uint64_t,uint64_t>>;
struct Point { int x, y; };

int main()
{
    // The linked list can be in either order. Compare against the
    // winding number rule, including tied edges and empty subrows.
    unsigned trials=0;
    for(int x=0; x<136; ++x)
        for(int y=0; y<136; ++y)
            for(int way : {-1,0,1})
            {
                const int a=(std::min)(x,y), b=(std::max)(x,y);
                const int first=(a&1) ? -1 : 1, second=(b&1) ? -1 : 1;
                const bool visible=!way || way*first>0;
                const bool expect=visible && !(first+second) && (a>>1)<(b>>1);
                int calls=0;
                vsfm::ScanPair(x,y,way,[&](size_t l,size_t r) {
                    if(l<r) calls += l==size_t(a>>1) && r==size_t(b>>1) ? 1 : 2;
                });
                if(calls!=int(expect)) return 1;
                ++trials;
            }

    unsigned prefixTrials=0;
    for(unsigned trial=1;trial<16384;++trial)
    {
        // Include an unpaired tail, nested contours and arbitrary
        // runs of coincident crossing coordinates.
        int keys[16], n=0;
        for(unsigned bits=trial;bits>1;bits>>=1)
        {
            keys[n]=2*(n/int(1+trial%5))+int(bits&1);
            ++n;
        }
        std::sort(keys,keys+n);
        for(int way:{0,1,-1})
        {
            Buffer reference,got;
            vsfm::ScanSpans<false>(keys,keys+n,way,[&](size_t l,size_t r) {reference.emplace_back(l,r);});
            vsfm::ScanSpans<true>(keys,keys+n,way,[&](size_t l,size_t r) {got.emplace_back(l,r);});
            if(got!=reference)return 40;
            ++prefixTrials;
        }
    }
    std::printf("%u sorted prefixes matched the winding scan\n",prefixTrials);

    vsfm::ScanMemo<Point,Buffer> memo;
    unsigned char types[16]={};
    Point path[16]={};
    std::vector<unsigned char> turns={0,1,0};
    Buffer positive(100,{15,63}), negative(90,{12,49}), ordinary(80,{63,77});
    std::shared_ptr<const Buffer> out;
    bool admit=false;
    auto find=[&](int way,const std::vector<unsigned char>* flags) {
        out=memo.Find(types,path,16,admit,way,flags);
        return bool(out);
    };
    if(find(1,&turns) || admit || find(1,&turns) || !admit) return 2;
    memo.Keep(types,path,16,positive,1,&turns);
    if(!find(1,&turns) || *out!=positive) return 3;
    if(find(-1,&turns) || find(1,nullptr) || find(0,nullptr)) return 4;
    memo.Keep(types,path,16,negative,-1,&turns);
    memo.Keep(types,path,16,ordinary);
    if(!find(-1,&turns) || *out!=negative || !find(0,nullptr) || *out!=ordinary) return 5;
    turns[1]=0;
    if(find(-1,&turns) || find(1,&turns)) return 6;
    turns[1]=1;
    turns.push_back(0);
    if(find(1,&turns)) return 7;
    turns.pop_back();
    types[11]=7;
    if(find(1,&turns)) return 8;
    types[11]=0;
    path[7].y=19;
    if(find(1,&turns)) return 9;
    path[7].y=0;
    if(!find(1,&turns) || *out!=positive) return 10;
    // The per-key byte limit also applies to per-figure reversal flags.
    std::vector<unsigned char> many(65536,0);
    if(find(1,&many) || admit) return 11;
    memo.Keep(types,path,16,negative,1,&many);
    if(find(1,&many) || !find(1,&turns) || *out!=positive) return 12;
    // All readers must see the complete original after a second
    // publisher arrives and after the table evicts their entry.
    const auto saved=out;
    memo.Keep(types,path,16,positive,1,&turns);
    if(!find(1,&turns) || saved!=out) return 13;
    positive[0]={1,2};
    if(saved->front()!=std::make_pair(uint64_t(15),uint64_t(63))) return 14;
    std::atomic<bool> failed{false};
    std::vector<std::thread> workers;
    for(int i=0; i<8; ++i)
        workers.emplace_back([&,i] {
            Point controls[16]={};
            Buffer local(100);
            bool keep=false;
            for(int j=0; j<2048; ++j)
            {
                // Collide deliberately on all three sampled points.
                const int key=(j/3+i*17)%143;
                controls[2].x=key;
                controls[8].y=1;
                auto x=memo.Find(types,controls,16,keep,1,&turns);
                auto span=std::make_pair(uint64_t(key),uint64_t(1000+key));
                if(!x)
                {
                    if(!keep) continue;
                    std::fill(local.begin(),local.end(),span);
                    memo.Keep(types,controls,16,local,1,&turns);
                    continue;
                }
                std::this_thread::yield();
                if(x->size()!=100 || x->front()!=span || x->back()!=span) failed=true;
            }
        });
    for(auto& t:workers) t.join();
    if(failed || saved->size()!=100 || saved->back()!=std::make_pair(uint64_t(15),uint64_t(63))) return 15;
    if(find(1,&turns)) return 16;
    // Width admission can precede or follow path admission. Reuse
    // must keep the source alive, even after both tables evict it.
    vsfm::WidenMemo<Buffer> expanded;
    Buffer input=*saved, border(128,{10,69}), result;
    const auto owners=saved.use_count();
    expanded.Keep(input,17,9,border);
    if(!expanded.Find(*saved,17,9,result,admit,saved) || result!=border ||
       saved.use_count()!=owners+1) return 17;
    result.clear();
    input[42].first++;
    if(expanded.Find(input,17,9,result,admit,saved)) return 18;
    expanded.Keep(*saved,19,9,border,saved);
    if(!expanded.Find(*saved,19,9,result,admit,saved) || result!=border ||
       saved.use_count()!=owners+2) return 19;
    result.clear();
    for(int rx=21; rx<80; ++rx) expanded.Keep(input,rx,9,border);
    if(expanded.Find(*saved,19,9,result,admit,saved) || saved.use_count()!=owners) return 20;
    // A few points can describe a tall shape. Bound big cached fills
    // by bytes even before reaching the entry count limit.
    if(memo.Find(types,path,2,admit) || admit) return 21;
    memo.Keep(types,path,3,input);
    auto small=memo.Find(types,path,3,admit);
    if(!small || *small!=input) return 22;
#if !defined(VSFM_DISABLE_SCAN_LARGE) && !defined(VSFM_DISABLE_SHARED_SCAN)
    if(sizeof(void*)==8)
    {
        Buffer large(100000,{3,5});
        for(int j=0; j<8; ++j)
        {
            path[1].x=j;
            memo.Keep(types,path,4,large);
            auto seen=memo.Find(types,path,4,admit);
            if(!seen || *seen!=large) return 23;
        }
        path[1].x=0;
        if(memo.Find(types,path,4,admit)) return 24;
        large.resize(131073);
        memo.Keep(types,path,4,large);
        if(memo.Find(types,path,4,admit)) return 25;
    }
#else
    Buffer tooLarge(32769,{3,5});
    memo.Keep(types,path,4,tooLarge);
    if(memo.Find(types,path,4,admit)) return 26;
#endif
    std::printf("%u pair scans and parallel directed fill cache transitions passed\n",trials);
    return 0;
}
