// Standalone MSVC Release test. Inject allocation failures in this
// executable only. Neither allocator override goes into the player.
#ifdef VSFM_RUNS_MFC_TEST
#include <afx.h>
#endif
#define VSFM_TEST_CHAIN_ROWS
#include "../src/subtitles/ScanRuns.h"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
#include <utility>

static int refuse=-1;
#ifndef VSFM_RUNS_NO_INJECTION
void* operator new[](size_t n)
{
    if(refuse>=0 && !refuse--)
    {
#ifdef VSFM_RUNS_MFC_TEST
        AfxThrowMemoryException();
#else
        throw std::bad_alloc();
#endif
    }
    if(void* p=std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }
#endif

using Span=std::pair<uint64_t,uint64_t>;
using Buffer=std::vector<Span>;
using Pool=vsfm::ScanRuns;
struct Edge { int next, posandflag; };
struct Line { int64_t x,dx; int first,stop,flag; };
using Lines=std::vector<Line>;
static size_t accepted=0, declined=0;

// Construct the linked lists exactly in input order. Sort copies of
// each list and test the original nonzero winding rule independently.
static bool attempt(Pool& pool,const Lines& lines,int height,int way,bool should,
                    int failure=-1,const Buffer* expected=nullptr,int points=64,bool compact=false)
{
    size_t n=0;
    for(auto& s:lines)n+=s.stop-s.first;
    std::vector<Edge> reference(n+1);
    const size_t capacity=n+1;
    std::unique_ptr<void,decltype(&std::free)> bytes(
        std::malloc(capacity*sizeof(Edge)+32),&std::free);
    if(!bytes)return false;
    auto* tail=static_cast<unsigned char*>(bytes.get())+capacity*sizeof(Edge);
    std::fill_n(tail,32,0xb7);
    Edge* edges=::new(bytes.get()) Edge[capacity];
    std::vector<size_t> heads(height),links(height);
    std::vector<int> row;
    Buffer got,ref;
    got.reserve(n/2);
    auto linked=[](const Line& line,Edge* edges,size_t* heads,size_t first) {
        int64_t x=line.x;
        for(int y=line.first;y<line.stop;++y)
        {
            const int key=2*int((x+32768)>>16)+line.flag;
            edges[first]={int(heads[y]),key};
            heads[y]=first++;
            x+=line.dx;
        }
    };
    {
        Pool::Scope scope(pool,&got,points,height);
        Pool::Scope nested(pool,&ref,points,height);
        if(pool.Add(&ref,edges,heads.data(),0,10,1,100,100))return false;
        size_t first=1;
        refuse=failure;
        for(const Line& line:lines)
        {
            linked(line,reference.data(),links.data(),first);
            if(!pool.Add(&got,edges,heads.data(),line.first,line.stop,line.flag,line.x,line.dx))
                linked(line,edges,heads.data(),first);
            first+=line.stop-line.first;
        }
        std::vector<uint32_t> rows;
        const bool done=pool.Draw(&got,edges,capacity,heads.data(),got,way,compact ? &rows : nullptr);
        if(compact && done && !rows.empty())
        {
            if(!got.empty() || rows.size()<size_t(height+1) ||
               rows[0]!=unsigned(height+1) || rows[height]!=rows.size())return false;
            for(int y=0;y<height;++y)
            {
                if(rows[y]>rows[y+1] || rows[y+1]>rows.size())return false;
                const uint64_t row=(uint64_t(y)<<32)+0x4000000040000000ull;
                for(unsigned j=rows[y];j<rows[y+1];++j)
                    got.emplace_back(row+(rows[j]&65535),row+(rows[j]>>16));
            }
        }
        const int left=refuse;
        refuse=-1;
        if(done!=should || (failure>=0 && left>=0))return false;
        if(edges!=bytes.get() || !std::all_of(tail,tail+32,[](unsigned char x){return x==0xb7;}))return false;
        if(!done)
        {
            if(!got.empty() || heads!=links)return false;
            for(size_t i=1; i<=n; ++i)
                if(edges[i].next!=reference[i].next || edges[i].posandflag!=reference[i].posandflag)return false;
            ++declined;
        }
        else ++accepted;
    }
    if(!should && !expected)return true;
    for(int y=0;y<height;++y)
    {
        row.clear();
        for(size_t i=links[y];i;i=reference[i].next)row.push_back(reference[i].posandflag);
        std::sort(row.begin(),row.end());
        int winding=0,first=0;
        const uint64_t base=(uint64_t(y)<<32)+0x4000000040000000ull;
        for(int edge:row)
        {
            const int sign=(edge&1) ? -1 : 1;
            if(!winding)first=edge>>1;
            winding+=sign;
            if(!winding && (!way || sign*way<0) && first<(edge>>1))
                ref.emplace_back(base+first,base+(edge>>1));
        }
    }
    return (!should || got==ref) && (!expected || *expected==ref);
}

// Compare the packed path with the independent linked-list oracle.
// Include ties, nested or crossing chains, isolated one-row turns,
// partial final vectors and both sides of the scratch limits.
static bool compactRows()
{
    Pool pool;
    Lines lines;
    std::mt19937 random(35173);
    auto check=[&](int height) {
        return attempt(pool,lines,height,0,true,-1,nullptr,256,true);
    };
    for(int trial=0;trial<72;++trial)
    {
        const int n=18+int(random()%53), h=640;
        lines.clear();
        for(int i=0;i<n;++i)
        {
            const int flag=int(random()&1);
            const size_t first=lines.size();
            int y=0;
            do
            {
                const int end=(std::min)(h,y+1+int(random()%115));
                const int64_t a=int64_t(random()%16000)<<16;
                const int64_t b=trial%3 ? int64_t(random()%16000)<<16 : a;
                lines.push_back({a,(b-a)/(end-y),y,end,flag});
                y=end;
            }
            while(y<h);
            if(!flag)std::reverse(lines.begin()+first,lines.end());
        }
        if(!check(h))return false;
    }
    // Independent smaller masks. Include the admission cutoffs,
    // both sides of the 8-key SIMD tail, and a nearly empty last row.
    for(int n=3;n<=18;++n)
    {
        const int h=(std::max)(512,(2048+n-1)/n);
        lines.clear();
        for(int i=n-1;i>=0;--i)
            lines.push_back({int64_t(i*17)<<16,i*47,0,h,i&1});
        if(!check(h))return false;
        --lines.back().stop;
        if(!check(h))return false;
        lines.push_back({3000000,0,0,1,0});
        lines.push_back({3000001,0,0,1,1});
        if(!check(h))return false;
    }
    for(int n:{62,64,66,127,128,129,384,385})
    {
        lines.clear();
        for(int i=n-1;i>=0;--i)
            lines.push_back({int64_t(i*23)<<16,0,0,256,i&1});
        if(!check(256))return false;
    }
    lines.clear();
    for(int i=0;i<64;++i)lines.push_back({int64_t(i*8)<<16,0,0,256,i&1});
    for(int x:{16383,16384,32767,65535,65536})
    {
        lines.back().x=int64_t(x)<<16;
        if(!check(256))return false;
    }
    return true;
}

static bool guards()
{
    Pool pool;
    Edge storage[1025], *edges=storage;
    size_t heads[512]={};
    std::vector<size_t> rowsBuffer(65537);
    for(int points:{8,9,8192,8193})
        for(int rows:{127,128,65536,65537})
        {
            Pool::Scope scope(pool,&pool,points,rows);
            const bool done=pool.Add(&pool,edges,rowsBuffer.data(),0,1,0,100,0);
            if(done!=(points>=9 && points<=8192 && rows>=128 && rows<=65536))return false;
            std::fill(rowsBuffer.begin(),rowsBuffer.end(),size_t(0));
        }
    for(int trial=0;trial<6;++trial)
    {
        Pool::Scope scope(pool,&pool,16,512);
        Buffer buf;
        std::fill_n(heads,512,size_t(0));
        if(!pool.Add(&pool,edges,heads,0,512,0,65536,0) ||
           !pool.Add(&pool,edges,heads,0,512,1,196608,0))return false;
        if(trial<4)
        {
            int first[]={-1,1,1,5}, end[]={1,513,42,5};
            if(pool.Add(&pool,edges,heads,first[trial],end[trial],trial==2 ? 2 : 1,1,0))return false;
        }
        if(trial==5)
        {
            buf.reserve(512);
            buf.emplace_back(1,2);
        }
        if(pool.Draw(&pool,edges,1025,heads,buf,0))return false;
        if(trial==5 ? buf.size()!=1 || buf.front()!=Span(1,2) : !buf.empty())return false;
        for(int i=0;i<512;++i)
        {
            const Edge a=edges[i+1],b=edges[i+513];
            if(heads[i]!=size_t(i+513) || a.next || b.next!=i+1 || a.posandflag!=2 || b.posandflag!=7)
                return false;
        }
    }
    return true;
}

static int captured(Pool& pool, FILE* f)
{
    int header[6];
    struct Packed { int64_t rounded,dx; int start,endFlag; };
    static_assert(sizeof(Packed)==24);
    while(std::fread(header,sizeof(header),1,f)==1)
    {
        const int way=header[0],h=header[1],n=header[2],m=header[3],len=header[4],points=header[5];
        if(n<1024 || n>262144 || m<0 || m>n/2 || len<1 || len>n || h<1 || h>1048577)return 7;
        Lines lines;
        int64_t samples=0;
        for(int i=0;i<len;++i)
        {
            Packed s;
            if(std::fread(&s,sizeof(s),1,f)!=1 || s.start<0 || s.endFlag/2>h || s.endFlag/2<=s.start)return 8;
            lines.push_back({s.rounded-32768,s.dx,s.start,s.endFlag/2,s.endFlag&1});
            samples+=s.endFlag/2-s.start;
        }
        if(samples!=n)return 14;
        std::vector<uint64_t> endpoints(2*m);
        if(m && std::fread(endpoints.data(),2*sizeof(uint64_t),m,f)!=size_t(m))return 9;
        Buffer ref;
        ref.reserve(m);
        for(int i=0;i<m;++i)ref.emplace_back(endpoints[2*i],endpoints[2*i+1]);
        const bool enabled=h>=128 && h<=65536 && points>=9 && points<=8192 && len<=8192 && n>=4*len;
        if(!attempt(pool,lines,h,way,enabled,-1,&ref,points))return 10;
    }
    return 0;
}

int main(int argc,char** argv)
{
    if(!compactRows())return 15;
    std::puts("compact row order, chain limits and full-width retries matched");
    accepted=declined=0;
    if(!guards())return 13;
    std::puts("entry bounds, invalid segments and output preconditions matched");
    Pool pool;
    std::mt19937 gen(0x5d649ef);
    Lines lines;
    for(int trial=0; trial<384; ++trial)
    {
        const int height=128+gen()%512;
        const int count=3+gen()%120;
        lines.clear();
        int samples=0;
        for(int i=0;i<count;++i)
        {
            const int first=gen()%height;
            const int last=first+1+gen()%(height-first);
            const int64_t x=(INT64_C(1)<<27)+gen()%10000000;
            const int64_t dx=int(gen()%200001)-100000;
            Line s{x,dx,first,last,int(gen()&1)};
            if(i && i%7==0)
            {
                s=lines.back();
                s.flag^=1;
            }
            lines.push_back(s);
            samples+=s.stop-s.first;
        }
        for(int way:{-1,0,1})
            if(!attempt(pool,lines,height,way,samples>=1024 && samples>=4*count))return 1;
    }
#ifndef VSFM_RUNS_NO_INJECTION
    for(int trial=0;trial<7;++trial)
    {
        Pool fresh;
        lines.assign(8192,{300000,0,0,4,1});
        if(!attempt(fresh,lines,128,-1,false,trial) ||
           !attempt(fresh,lines,128,0,true))return 2;
    }
    std::puts("all seven scratch allocation failures and retries matched");
#endif
    // The two directed sides may begin at any point. Their intervals
    // need not have matching endpoints, and may cross at a subrow.
    lines={{400000,1023,0,117,0},{700000,301,117,529,0},{600000,177,529,1024,0},
           {900000,-451,687,1024,1},{550000,234,275,687,1},{670000,-889,0,275,1}};
    for(int i=0;i<12;++i)
    {
        for(int way : {-1,0,1}) if(!attempt(pool,lines,1024,way,true)) return 31;
        std::rotate(lines.begin(),lines.begin()+1,lines.end());
        if(i==5) std::reverse(lines.begin(),lines.end());
    }
    // An overlap and compensating gap keep the total sample count equal.
    lines[0].first+=2;
    lines[1].stop+=2;
    for(int way : {-1,0,1}) if(!attempt(pool,lines,1024,way,true)) return 32;
    for(int n:{1023,1024,1025,65536})
    {
        lines.assign(1,{200000000,53,0,n,0});
        if(!attempt(pool,lines,n,1,n>=1024))return 3;
    }
    lines.assign(4,{110000000,-63,0,65536,0});
    if(!attempt(pool,lines,65536,0,true))return 4;
    lines.push_back({110000,10,65000,65001,1});
    if(!attempt(pool,lines,65536,0,false))return 5;
    lines.assign(8192,{100000000,9,19,23,1});
    if(!attempt(pool,lines,256,0,true))return 6;
    lines.push_back(lines.front());
    if(!attempt(pool,lines,256,0,false))return 11;
    std::printf("%zu grouped and %zu linked cases matched\n",accepted,declined);
    accepted=declined=0;
    for(int i=1;i<argc;++i)
    {
        auto* f=std::fopen(argv[i],"rb");
        if(!f)return 12;
        const int status=captured(pool,f);
        std::fclose(f);
        if(status)return status;
    }
    if(argc>1)std::printf("%zu grouped and %zu linked captures matched the original envelopes\n",accepted,declined);
    return 0;
}
