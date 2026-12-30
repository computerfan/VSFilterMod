// cl /nologo /EHsc /O2 /std:c++17 tests\frame_coverage.cpp
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>
#include <new>
#include "../src/subtitles/FrameCoverage.h"

using namespace vsfm::frame_coverage;
using Body = std::shared_ptr<vsfm::SharedBody>;
static void need(bool ok)
{
    if(!ok) std::abort();
}
static thread_local bool fail = false;
void* operator new(std::size_t n)
{
    if(fail) throw std::bad_alloc();
    if(void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
static unsigned char* make(unsigned value)
{
    auto* p = (unsigned char*)vsfm::BigAlloc(1024);
    need(p != nullptr);
    std::fill_n(p,1024,(unsigned char)value);
    return p;
}

int main()
{
    Spans a;
    for(uint64_t i=0; i<2048; ++i) a.emplace_back((i<<32)+10,(i<<32)+114);
    Spans b = a, different = a;
    different[53].second += 3; // same hint, different unsampled endpoint
    Body retained;
    {
        Table t;
        Bind bind(t);
        {
            Claim incomplete;
            need(!incomplete.find(a,41,257,3,4,retained));
        }
        {
            Claim failed;
            need(!failed.find(a,41,257,3,4,retained));
            auto* raw = make(17);
            fail = true;
            failed.publish(raw,retained);
            fail = false;
            need(!retained && raw[0]==17 && raw[1023]==17);
            vsfm::BigFree(raw);
        }
        {
            Claim first;
            need(!first.find(a,41,257,3,4,retained));
            first.publish(make(55),retained);
            need(retained && retained->pixels[1023] == 55);
        }
        for(int n=0; n<6; ++n)
        {
            Claim q;
            Body v;
            const bool hit = q.find(n==0 ? different : b, 41+(n==1),257+(n==2),3+(n==3),4+(n==4),v);
            need(hit == (n==5) && (hit ? v==retained : !v));
        }
        {
            Table nested;
            Bind isolation(nested);
            Claim q;
            Body v;
            need(!q.find(a,41,257,3,4,v));
            q.publish(make(63),v);
            need(v!=retained && v->pixels[5]==63);
        }
        Claim again;
        Body v;
        need(again.find(a,41,257,3,4,v) && v == retained);
    }
    need(retained.use_count()==1 && retained->pixels[1023]==55);
    need(Table::current()==nullptr);
    {
        Claim inactive;
        Body v;
        need(!inactive.find(a,41,257,3,4,v));
    }
#ifndef VSFM_DISABLE_PHASE_TRANSFER
    {
        Table t;
        Bind bind(t);
        const auto limit = t.available;
        t.offer(a,41,257,3,4,retained); // no request
        need(t.available==limit);
        t.request(a,41,257,3,4);
        t.offer(different,41,257,3,4,retained);
        t.offer(a,42,257,3,4,retained);
        t.offer(a,41,258,3,4,retained);
        t.offer(b,41,257,3,3,retained);
        need(t.available==limit);
        t.offer(b,41,257,3,4,retained);
        t.offer(a,41,257,3,4,retained);
        need(t.available==limit-2*41*257);
        auto prior = std::weak_ptr<vsfm::SharedBody>(retained);
        retained.reset();
        need(!prior.expired());
        Body v;
        Claim hit;
        need(hit.find(b,41,257,3,4,v) && v->pixels[0]==55);
        t.request(b,41,257,2,4);
        t.available=2*41*257-1;
        t.offer(b,41,257,2,4,v);
        Claim denied;
        Body output;
        need(!denied.find(b,41,257,2,4,output));
        denied.publish(make(16),output);
        need(output && output!=v && output->pixels[1023]==16);
        std::puts("Phase transfers matched every endpoint, stride, request, release and size cap");
    }
#endif
    // Two outlines of the same body with identical bounds, stride, pad
    // and number of spans. Only an unsampled inner endpoint changes.
    Body pair;
    {
        Spans outer = a;
        for(auto& s:outer) { s.first -= 3; s.second += 3; }
        Spans copy = outer, altered = outer;
        altered[53].second -= 1;
        Table t;
        Bind bind(t);
        {
            Claim abandoned;
            need(!abandoned.find(a,41,257,67,68,pair,&outer));
        }
        {
            Claim failed;
            need(!failed.find(a,41,257,67,68,pair,&outer));
            auto* raw = make(19);
            fail = true;
            failed.publish(raw,pair);
            fail = false;
            need(!pair && raw[0] == 19 && raw[1023] == 19);
            vsfm::BigFree(raw);
        }
        {
            Claim first;
            need(!first.find(a,41,257,67,68,pair,&outer));
            first.publish(make(79),pair);
            need(pair && pair->pixels[1023] == 79);
        }
        // Adding 64 to a coordinate collides in slot() and preserves
        // both low phases. The actual padded offsets must still differ.
        for(int i=0; i<8; ++i)
        {
            Claim q;
            Body v;
            const Spans* edge = i==0 ? nullptr : i==1 ? &altered : &copy;
            const bool hit = q.find(i==2 ? different : b,41+(i==3),257+(i==4),
                                    i==5 ? 3 : 67,i==6 ? 4 : 68,v,edge);
            need(hit == (i==7) && (hit ? v == pair : !v));
        }
        std::vector<std::thread> readers;
        for(int k=0; k<6; ++k)
            readers.emplace_back([&,k] {
                Bind active(t);
                for(int j=0; j<128; ++j)
                {
                    Claim q;
                    Body v;
                    const bool match = (j+k)%2 == 0;
                    need(q.find(b,41,257,67,68,v,match ? &copy : &altered) == match);
                    need(match ? v == pair && v->pixels[j] == 79 : !v);
                }
            });
        for(auto& reader:readers) reader.join();
    }
    // The lookup no longer owns either vector. Only the bitmap survives.
    need(pair.use_count()==1 && pair->pixels[0]==79 && pair->pixels[1023]==79);
    {
        Table body;
        Bind bind(body);
        Body v;
        Claim q;
        need(!q.find(a,41,257,67,68,v));
        q.publish(make(37),v);
        Claim wide;
        Body other;
        need(!wide.find(a,41,257,67,68,other,&b) && !other);
    }
    std::puts("Dual-mask endpoints, padding, first-owner failure, concurrent lookup and lifetime matched");
    for(int round=0; round<8; ++round)
    {
        Table t;
        std::atomic<int> produced{0};
        std::vector<std::thread> workers;
        for(int k=0; k<12; ++k)
            workers.emplace_back([&,k] {
                Bind active(t);
                for(int j=0; j<256; ++j)
                {
                    const int p = (j+3*k)%8;
                    Claim q;
                    Body v;
                    if(!q.find((k&1)?a:b,41,257,p,2,v))
                    {
                        q.publish(make(p+round),v);
                        ++produced;
                    }
                    need(v && v->pixels[1023]==p+round && v->pixels[0]==p+round);
                }
            });
        for(auto& w:workers) w.join();
        need(produced==8);
    }
    std::puts("24576 requests across 8 tables, 64 shared masks, phase, shape, nested, lifetime and allocation guards matched");
}
