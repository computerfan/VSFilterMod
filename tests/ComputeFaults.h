#pragma once
// Compiled only into an explicit private test build. These cases exercise
// the real driver thread and completion path, including after successful use.
namespace vsfm {
namespace gpu {
struct ComputeFaults
{
    char name[48]{};
    unsigned calls = 0;
    static void hold()
    {
        // Also permit a failed test to exit without outside intervention.
        char flag[8];
        for(int i=0; i<1000 && GetEnvironmentVariableA("VSFM_TEST_HOLD", flag, sizeof flag); ++i)
            Sleep(10);
    }

    ComputeFaults()
    {
        DWORD n = GetEnvironmentVariableA("VSFM_TEST_FAULT", name, sizeof name);
        if(!n || n >= sizeof name) name[0] = 0;
        if(!strcmp(name, "hold-init"))
        {
            hold();
            throw std::runtime_error("abandoned initialization");
        }
        if(!strcmp(name, "startup")) throw std::runtime_error("test initialization");
    }

    static bool preparing(const Header& p) { return p.prepare != 0; }
    static bool vkNoise(const Header& p) { return p.backend == Vulkan; }
    static bool vkNoise(const particles::Packet&) { return false; }
    static bool preparing(const glass::Header&) { return false; }
    static bool vkNoise(const glass::Header&) { return false; }
    static bool preparing(const canvas::Header&) { return false; }
    static bool vkNoise(const canvas::Header&) { return false; }
    static bool preparing(const formulas::Header& p) { return p.prepare != 0; }
    static bool vkNoise(const formulas::Header&) { return false; }
    static void spoil(formulas::Header& p) { memset(formulas::DataOf(&p), 0x3f, 4ull*p.data); }
    // whole frames that have light in them: glows, rays or glass
    template<class Packet> static bool light(const Packet&) { return false; }
    static bool light(const canvas::Header& p) { return p.field != 0; }
    static void spoil(canvas::Header& p) { memset(canvas::PictureOf(&p), 0xff, 4ull*p.squares*canvas::SquarePixels); }
    static void spoil(glass::Header& p) { memset(glass::PictureOf(&p), 0xff, 4ull*p.picture); }
    static bool preparing(const particles::Packet& p) { return p.prepare != 0; }
    static void spoil(Header& p) { memset(Output(&p), 0xff, 4ull*p.data[0]*p.data[1]); }
    static void spoil(particles::Packet& p) { p.pixels[0] ^= 1; }

    template<class Packet, class Draw>
    bool run(Packet& packet, Draw draw)
    {
        if(preparing(packet)) return (strcmp(name, "no-gl") || !vkNoise(packet)) && draw();
        if(vkNoise(packet) && (!strcmp(name, "slow-vk") || !strcmp(name, "no-gl"))) Sleep(125);
        if(!strcmp(name, "light-different"))
        {
            const bool ok = draw();
            if(ok && light(packet)) spoil(packet);
            return ok;
        }
        const bool late = !strncmp(name, "late-", 5);
        const bool probe = !strncmp(name, "probe-", 6);
        // Make the concurrent sample uncompetitive, then fail while
        // the caller waits before starting the second CPU reference.
        if(probe && !calls) Sleep(150);
        if(++calls != (late ? 5u : probe ? 2u : 1u)) return draw();
        const char* action = name + (late ? 5 : probe ? 6 : 0);
        if(!strcmp(action, "throw")) throw std::runtime_error("test dispatch");
        if(!strcmp(action, "status")) return false;
        // Finish after the host's timeout to test retained packet ownership.
        if(!strcmp(action, "timeout")) Sleep(1000);
        if(!strcmp(action, "hold")) hold();
        bool ok = draw();
        if(ok && !strcmp(action, "different")) spoil(packet);
        return ok;
    }
};
}
}
