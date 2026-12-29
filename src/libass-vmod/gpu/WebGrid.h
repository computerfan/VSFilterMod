#pragma once

#include "Device.h"
#include "../../subtitles/MadeTags.h"
#include <algorithm>
#include <cstring>

// Wasm32 ABI for web/grid.mjs. One batch can advance several simulation
// steps. Each plane has a separate allocation, identified by the address
// of pixel (0,0) in Wasm. Intermediate results stay on the device.
namespace vsfm { namespace made {

// Keep the original kRun origins. ReadAlong may snap the first sample
// of a group and then advance by exactly one texel. Include both that
// path and the generic bilinear read, with a zero border on each plane.
struct WebArea
{
    int left, top, right, bottom;

    template<class X, class Y>
    WebArea(const Program& p, const Picture* pics, unsigned channels, int w, int h, float dx, X x, Y y)
        : left(0), top(0), right(w), bottom(h)
    {
        if(!channels || (p.zeroMask & channels) != channels) return;
        int l = w, t = h, r = 0, b = 0;
        for(int i = 0; i < pPasses + kMostPasses; ++i)
        {
            if(!p.Uses(i)) continue;
            const Picture& q = pics[i];
            if(q.frame) return;
            if(!q.plane[0]) continue;
            const int* a = q.content;
            if(a[2] < 0 || q.loX != -1 || q.loY != -1 || !(q.sx > 0 && q.sy > 0)) return;
            if(a[0] >= a[2] || a[1] >= a[3]) continue;
            for(int k = 0; k < w; k += kRun)
            {
                const float origin = x(k);
                const int n = std::min(kRun, w - k);
                const float start = (origin - q.x0) * q.sx - q.originX;
                const float end = (origin + (n - 1) * dx - q.x0) * q.sx - q.originX;
                if(start > a[2] + 2 || std::max(end, start + n) < a[0] - 2) continue;
                l = std::min(l, k);
                r = std::max(r, k + n);
            }
            for(int j = 0; j < h; ++j)
            {
                const float v = (y(j) - q.y0) * q.sy - q.originY;
                if(v < a[1] - 2 || v > a[3] + 2) continue;
                t = std::min(t, j);
                b = std::max(b, j + 1);
            }
        }
        if(l >= r || t >= b) l = r = t = b = 0;
        left = l; top = t; right = r; bottom = b;
    }
};

// If a final formula sees a single picture on exact texel centres, find
// empty runs inside its bounds too. Keep every original run origin, even
// when only the right-hand tail is transparent. The CPU and ReadAlong
// must round the first coordinate identically for a fractional scale.
struct WebRuns
{
    std::vector<unsigned char> lengths;
    int stride;
    uint64_t pixels;

    static int Length(const float* row, int n)
    {
        // Negative zero can conservatively count as occupied.
        while(n >= 16)
        {
            const float* p = row + n - 16;
            const v128_t a = wasm_v128_or(wasm_v128_load(p), wasm_v128_load(p + 4));
            const v128_t b = wasm_v128_or(wasm_v128_load(p + 8), wasm_v128_load(p + 12));
            if(wasm_v128_any_true(wasm_v128_or(a,b))) return n;
            n -= 16;
        }
        while(n && row[n - 1] == 0) --n;
        return n;
    }

    static bool Centre(float x, int& i)
    {
        if(!(std::abs(x) < 1e6f)) return false;
        const float near_ = 1.0f / 1024;
        i = (int)(x + near_ + 1048576) - 1048576;
        return x - i < near_;
    }

    template<class X, class Y>
    WebRuns(const Program& p, const Picture* pics, unsigned channel, int w, int h, float dx, X x, Y y)
        : stride((w + kRun - 1) / kRun), pixels((uint64_t)w*h)
    {
        if(!(p.zeroMask & channel) || pixels < 4096 || pixels > (128u << 20)) return;
        int source = -1;
        for(int i = 0; i < pPasses + kMostPasses; ++i)
            if(p.Uses(i))
            {
                if(source >= 0) return;
                source = i;
            }
        if(source < 0) return;
        const Picture& q = pics[source];
        if(!q.plane[0] || q.frame || q.loX != -1 || q.loY != -1) return;
        std::vector<int> columns(stride), rows(h);
        for(int i = 0; i < stride; ++i)
        {
            const float a = x(i * kRun);
            const float step = ((a + 7 * dx) - a) * q.sx * (1.0f / 7);
            if(!(step > .998f && step < 1.002f) || !Centre((a - q.x0) * q.sx, columns[i])) return;
            columns[i] -= q.originX;
        }
        for(int j = 0; j < h; ++j)
        {
            if(!Centre((y(j) - q.y0) * q.sy, rows[j])) return;
            rows[j] -= q.originY;
        }
        const int mask = p.Channels(source);
        lengths.resize((size_t)stride * h);
        pixels = 0;
        for(int j = 0; j < h; ++j)
        {
            if(rows[j] < 0 || rows[j] >= q.hiY) continue;
            for(int i = 0; i < stride; ++i)
            {
                const int start = columns[i], a = std::max(0, start);
                const int end = std::min(q.hiX, start + std::min(kRun, w - i*kRun));
                if(end <= a) continue;
                int n = 0;
                for(int c = 0; c < 4; ++c) if(mask & (1 << c))
                {
                    const float* data = q.plane[c] ? q.plane[c] : q.plane[0];
                    n = std::max(n, Length(data + rows[j] * q.pitch + a, end - a));
                    if(n == end - a) break;
                }
                if(n) n += a - start;
                lengths[j*stride + i] = (unsigned char)n;
                pixels += n;
            }
        }
    }

    int Count(int a, int r, int n) const
    {
        return lengths.empty() ? n : lengths[r * stride + a/kRun];
    }
};

class WebGrid
{
    struct Dispatch
    {
        const int* code;
        uint32_t length, mask, offset;
    };
    struct Transfer
    {
        uint32_t after, offset;
        const void* cpu;
        uint32_t length;
    };
    struct Batch
    {
        const Dispatch* calls;
        uint32_t count;
        const Transfer* transfers;
        uint32_t moves;
        const uint32_t* params;
        uint32_t length, words;
        const int* perm;
        uint64_t previous, next;
    };
    static_assert(sizeof(Batch) == 48 && sizeof(Transfer) == 16 && sizeof(Dispatch) == 16, "Wasm32 grid ABI");

    std::vector<Dispatch> calls;
    std::vector<Transfer> transfers;
    std::vector<uint32_t> params;
    std::map<const float*, uint32_t> slots;
    uint32_t words = 1; // address zero represents an empty picture
    bool valid = true;

    void Put(float x)
    {
        uint32_t bits;
        memcpy(&bits, &x, 4);
        params.push_back(bits);
    }

    uint32_t Plane(const float* center, size_t pad, size_t size, bool upload, const Picture* pic = nullptr)
    {
        if(!center) return 0;
        const auto found = slots.find(center);
        if(found != slots.end()) return found->second;
        if(size > (32u << 20) - words) { valid = false; return 0; }
        const uint32_t offset = words;
        words += size;
        // A null source clears a scratch plane, including its zero border.
        // Keep the original pitch and coordinate arithmetic on the GPU.
        // A clear of the guaranteed-zero rows needs no host transfer.
        if(upload && pic && pic->content[2] >= 0 && pic->loY == -1 &&
           pic->content[1] <= pic->content[3] && pic->content[3] <= pic->hiY)
        {
            const size_t a = (pic->content[1] + 1) * pic->pitch;
            const size_t b = (pic->content[3] + 1) * pic->pitch;
            if(a) transfers.push_back({0, offset, nullptr, a});
            if(b > a) transfers.push_back({0, offset + a, center - pad + a, b - a});
            if(size > b) transfers.push_back({0, offset + b, nullptr, size - b});
        }
        else transfers.push_back({0, offset, upload ? center - pad : nullptr, size});
        return slots[center] = offset + pad;
    }

public:
    void Bind(const float* center, size_t pitch, size_t size, bool upload)
    {
        Plane(center, pitch+1, size, upload);
    }

    void Copy(const float* center, size_t pitch, size_t size, float* dest)
    {
        if(valid) transfers.push_back({calls.size(), slots.at(center) - pitch - 1, dest, size});
    }

    // Origins are evaluated in double on the CPU exactly as in Program::Run,
    // once per row and per kRun columns. Only intra-run increments use f32.
    template<class X, class Y>
    void Add(const Program& p, const float* whole, const Picture* pics, int w, int h,
             float dx, float boxX, float boxY, X x, Y y, float* const out[4], uint32_t aligned = 0)
    {
        if(!valid || p.gridCode.empty() || calls.size() >= 512 || params.size() > (1u << 20))
        {
            valid = false;
            return;
        }
        const uint32_t pitch = w + 2, size = pitch * (h + 2);
        int mask = 0;
        params.resize((params.size()+63) & ~size_t(63)); // WebGPU dynamic storage offset
        const size_t start = params.size();
        params.push_back(w);
        params.push_back(h);
        for(int c = 0; c < 4; ++c)
        {
            if(out[c]) mask |= 1 << c;
            params.push_back(Plane(out[c], pitch+1, size, false));
        }
        Put(dx);
        Put(boxX);
        Put(boxY);
        params.push_back((w+kRun-1)/kRun);
        // Every referenced picture has the same layout as KernelRead.
        for(int i = 0; i < pPasses+kMostPasses; ++i)
        {
            const Picture& q = pics[i];
            const int channels = p.Channels(i);
            if(!channels || !q.plane[0]) { params.resize(params.size()+14); continue; }
            const size_t pad = -(q.loY*q.pitch + q.loX);
            const size_t length = q.pitch * (q.hiY-q.loY+1);
            for(int c = 0; c < 4; ++c)
            {
                const float* base = q.plane[c] ? q.plane[c] : q.plane[0];
                params.push_back((channels >> c & 1) ? Plane(base, pad, length, true, &q) : 0);
            }
            params.push_back(q.pitch);
            params.push_back(q.loX); // loX == loY on all non-video planes
            params.push_back(q.hiX);
            params.push_back(q.hiY);
            Put(q.x0); Put(q.y0); Put(q.sx); Put(q.sy);
            params.push_back(q.originX);
            params.push_back(q.originY);
        }
        static_assert(kRun == 128 && pPasses+kMostPasses == 15, "WebGPU parameter layout");
        for(int cell : p.gridConstants) Put(whole[cell*8]);
        for(int k = 0; k < w; k += kRun) Put(x(k));
        for(int r = 0; r < h; ++r) Put(y(r));
        calls.push_back({p.gridCode.data(), p.gridCode.size(), (1u << 20) | (aligned << 4) | (uint32_t)mask, start});
    }

    // Merge normal source-over into the final formula dispatch. The pitch
    // may be wider than the cropped grid. Unchanged pixels between rows
    // make the round trip as raw u32, including the inverse alpha byte.
    void Composite(const WebTarget& target, int x, int y, int w, int h)
    {
        if(!valid || calls.empty()) return;
        const size_t length = size_t(h - 1) * target.pitch + w;
        if(length > (32u << 20) - words) { valid = false; return; }
        const uint32_t offset = words;
        words += length;
        transfers.push_back({0, offset, target.pixels, length});
        Dispatch& d = calls.back();
        d.mask |= (1u << 19) | 15u;
        params[d.offset + 2] = offset;
        params[d.offset + 3] = target.pitch;
        memcpy(&params[d.offset + 4], &target.opacity, sizeof(float));
        params[d.offset + 5] = params.size() - d.offset;
        for(int row = 0; row < 4; ++row)
            for(int col = 0; col < 4; ++col)
                Put(target.dither[(y + row) & 3][(x + col) & 3]);
        transfers.push_back({calls.size(), offset, target.pixels, length});
    }

    bool Run(bool shortJob = true, uint64_t* state = nullptr)
    {
        if(!valid || calls.empty()) return false;
        // Only the owning JSPI thread can run a grid. Label each completed
        // simulation step range independently of the addresses of its planes.
        static thread_local uint64_t serial = 0;
        const Batch batch = {calls.data(), calls.size(), transfers.data(), transfers.size(),
                             params.data(), params.size(), words, g_perm,
                             state ? *state : 0, state ? ++serial : 0};
        if(!vmod::runWebGrid(&batch, (int)calls.size(), shortJob)) return false;
        if(state) *state = batch.next;
        return true;
    }
};

} }
