#include "../../subtitles/MadeCode.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <thread>

using namespace vsfm::made;

// A one-page module. cells returns 128. step stores float(n) at zero and
// returns the number of points. points returns zero. The third variant
// attempts an f32.store of an i32 and must fail validation in either mode.
static const std::string header =
    "AGFzbQEAAAABEANgAn9/AX9gAX8Bf2AAAX8DBAMAAQIFAwEAAQcoAwp2bW9lX2NlbGxzAAAJ"
    "dm1vZV9zdGVwAAELdm1vZV9wb2ludHMA";
static const std::string one = header + "AgoZAwUAQYABCwwAQQAgALI4AgBBAQsEAEEACw==";
static const std::string two = header + "AgoZAwUAQYABCwwAQQAgALI4AgBBAgsEAEEACw==";
static const std::string invalid = header + "AgoYAwUAQYABCwsAQQBBADgCAEEBCwQAQQAL";

static bool check(Mover& mover, int n, size_t count)
{
    if(!mover.Cells(4,4) || !mover.Step(n) || mover.Spent() <= 0) return false;
    std::vector<float> points;
    mover.Points(points);
    return points.size() == kPoint*count && points[0] == n;
}

#define CHECK(expr) do { if(!(expr)) { fprintf(stderr,"Failed: %s (%s)\n",#expr,why.c_str()); return 1; } } while(0)

int main(int argc, char** argv)
{
    std::string why;
    bool jit = VMOD_EXPECT_JIT;
    if(argc > 1 && !strcmp(argv[1],"--restricted"))
    {
        // The policy applies only to this test executable. Never opt out.
        PROCESS_MITIGATION_DYNAMIC_CODE_POLICY policy = {};
        policy.ProhibitDynamicCode = 1;
        if(!SetProcessMitigationPolicy(ProcessDynamicCodePolicy,&policy,sizeof(policy))) return 77;
        jit = false;
    }
    for(int cycle = 0; cycle < 2; ++cycle)
    {
        auto code = Module::Read(one,why);
        CHECK(code && code->Compiled() == jit && Module::Read(one,why) == code);
        Mover first(code);
        CHECK(check(first,31,1));
        SetInterpreted(true);
        auto fallback = Module::Read(one,why);
        CHECK(fallback && !fallback->Compiled() && fallback != code);
        Mover second(fallback);
        CHECK(check(second,31,1) && second.Spent() == first.Spent());
        SetInterpreted(false);
        auto again = Module::Read(one,why);
        CHECK(again && again->Compiled() == jit && again != fallback);
        CHECK(!Module::Read(invalid,why) && !why.empty());
        CHECK(check(first,17,1) && check(second,18,1));
        Mover limited(again);
        CHECK(!limited.Cells(4,4,0) && !limited.Error().empty());

        // One stream continues to execute while another loads and frees
        // different modules in the same process-wide code cache.
        std::atomic<bool> ok{true};
        std::thread running([&] {
            for(int i=0; i<256; ++i) if(!check(first,i,1)) ok=false;
        });
        for(int i=0; i<12; ++i)
        {
            auto other = Module::Read(two,why);
            if(!other || other->Compiled() != jit) { ok=false; break; }
            Mover concurrent(other);
            if(!check(concurrent,i,2)) ok=false;
        }
        running.join();
        CHECK(ok && check(first,99,1));
    }
    printf("Module reloads, validation, work limits and concurrency passed (%s)\n",
           jit ? "Fast JIT" : "interpreter");
    return 0;
}
