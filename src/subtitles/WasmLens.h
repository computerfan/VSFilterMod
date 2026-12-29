/*
 * Rational and trigonometric coefficients adapted from AMD AOCL-LibM
 * src/optimized/{asin,atan,sin}.c at 155b5ab00879dd0d4fcf89aa602415ced5546218
 * https://github.com/amd/aocl-libm-ose
 *
 * Copyright (C) 2008-2022 Advanced Micro Devices, Inc. All rights reserved.
 * Copyright (C) 2008-2023 Advanced Micro Devices, Inc. All rights reserved.
 * Copyright (C) 2008-2026 Advanced Micro Devices, Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 * 3. Neither the name of the copyright holder nor the names of its contributors
 *    may be used to endorse or promote products derived from this software without
 *    specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT,
 * INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
 * BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA,
 * OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 *
 */

#pragma once

#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

// WebAssembly lacks a compulsory fused multiply-add. A one-bit change in
// a ray can lower a fully opaque card mask by one at final truncation.
// Use the same rounding sequence as the Windows x64 floating point path.
namespace vsfm {
namespace lens {

// Horner steps have |c| >= |a*b|. FastTwoSum gives the exact addition
// error. Only an exact midpoint can change when the product's low bits
// are restored. Defer those cases to the software fma.
static inline double MulAdd(double a, double b, double c)
{
    const double p = a*b, s = p+c, r = (c-s)+p;
    return s+r*(1.0+DBL_EPSILON) == s ? s : std::fma(a,b,c);
}

static constexpr double HalfPi = 1.5707963267948966;
static constexpr double Tail = 6.123233995736766e-17;

// Reduce the positive ray angle to the nearest quadrant. Carry the
// remainder's low bits into both corrections after the range reduction.
static inline void Angles(double x, double& s, double& c)
{
    if(!(x >= 0 && x < 4*HalfPi))
    {
        s = sin(x);
        c = cos(x);
        return;
    }
    if(x < 1./8192)
    {
        s = x-x*x*x/6;
        c = 1-x*x*.5;
        return;
    }
    const int n = int(x*(1./HalfPi) + 0.5);
    const double hi = x-n*HalfPi, low = n*Tail;
    const double r = hi-low, d = (hi-r)-low;
    const double z = r*r, p = z*r;
    double a = MulAdd(z,1.5918144304485914e-10,-2.5051132068021698e-8);
    a = MulAdd(z,a,2.7557316103728802e-6);
    a = MulAdd(z,a,-0.00019841269836761127);
    a = MulAdd(z,a,0.00833333333333095);
    double b = MulAdd(z,-1.138263981623609e-11,2.0876146382372144e-9);
    b = MulAdd(z,b,-2.755731727234489e-7);
    b = MulAdd(z,b,2.4801587298767044e-5);
    b = MulAdd(z,b,-0.0013888888888887398);
    b = MulAdd(z,b,1./24);
    if(!n)
    {
        s = MulAdd(p,MulAdd(z,a,-1./6),r);
        c = MulAdd(z,MulAdd(z,b,-0.5),1);
        return;
    }
    const double h = 0.5*z, v = 1-h;
    const double sr = r + std::fma(p,-1./6,z*(p*a-0.5*d)+d);
    const double cr = v + (((1-v)-h) + std::fma(z*z,b,-r*d));
    s = (n&1) ? cr : sr;
    c = (n&1) ? -sr : cr;
    if(n&2) { s = -s; c = -c; }
}

static inline double Asin(double x)
{
    const bool large = x >= 0.5;
    const double z = large ? (1-x)*0.5 : x*x;
    double p = MulAdd(z,4.82901920344787e-5,0.0010924269723507467);
    p = MulAdd(z,p,-0.054998980923568586);
    p = MulAdd(z,p,0.27555817525693765);
    p = MulAdd(z,p,-0.4450172168676356);
    p = MulAdd(z,p,0.22748583555693502);
    double q = MulAdd(z,0.10586942208720437,-0.9436391370324927);
    q = MulAdd(z,q,2.76568859157271);
    q = MulAdd(z,q,-3.2843150572095867);
    q = MulAdd(z,q,1.3649150133416104);
    const double u = z*p/q;
    if(!large) return MulAdd(x,u,x);
    if(!z) return HalfPi;
    // asin(x) = pi/2 - 2 asin(sqrt((1-x)/2)). Separate the high
    // part of the root so that its square and the subtraction are exact.
    const double root = sqrt(z);
    uint64_t bits;
    std::memcpy(&bits,&root,sizeof bits);
    bits &= UINT64_C(0xffffffff00000000);
    double high;
    std::memcpy(&high,&bits,sizeof bits);
    const double rest = (z-high*high)/(root+high);
    const double corr = std::fma(2*root,u,2*rest-Tail);
    return 0.5*HalfPi + ((0.5*HalfPi-2*high)-corr);
}

static inline double Atan(double x)
{
    // Subtract the direction of a nearby slope. The residual is in
    // [-7/16, 7/16] so a single rational approximation covers it.
    double head = 0, tail = 0;
    if(x > 39./16)
    {
        head = HalfPi; tail = Tail;
        x = -1/x;
    }
    else if(x > 19./16)
    {
        head = 0.982793723247329; tail = 1.3903311031230995e-17;
        x = (x-1.5)/(1+1.5*x);
    }
    else if(x > 11./16)
    {
        head = HalfPi*0.5; tail = Tail*0.5;
        x = (x-1)/(x+1);
    }
    else if(x > 7./16)
    {
        head = 0.4636476090008061; tail = 2.269877745296168e-17;
        x = (2*x-1)/(x+2);
    }
    const double z = x*x;
    double p = MulAdd(z,0.00014231690334231778,0.030445591950485303);
    p = MulAdd(z,p,0.22063878071666743);
    p = MulAdd(z,p,0.4476772068054975);
    p = MulAdd(z,p,0.2682979205325459);
    double q = MulAdd(z,0.03895258739447422,0.4246025942038471);
    q = MulAdd(z,q,1.4125425993195893);
    q = MulAdd(z,q,1.8259678773750707);
    q = MulAdd(z,q,0.8048937615976377);
    return head + (x-(x*z*p/q-tail));
}


// Neighbouring cards, symmetric pixels and successive frames frequently
// share a ray angle. Only the lens model and exact squared radius matter.
// Screen coordinates select a slot, never determine a match. Allocate
// 12.5 KiB at a time, bounded by 24 x 24 tiles per rendering thread.
static inline void Factors(int model, double px, double py, double square, double& s, double& c)
{
    struct Direction { double square, s, c; };
    struct Tile
    {
        Direction rays[16][32];
        uint8_t model[16][32];
    };
    static thread_local std::unique_ptr<Tile> tiles[24][24];
    Direction* entry = nullptr;
    if(px < 65536 && py < 65536)
    {
        const unsigned x = unsigned(px), y = unsigned(py);
        auto& tile = tiles[(y/16)%24][(x/32)%24];
        if(!tile) tile.reset(new(std::nothrow) Tile{});
        if(tile)
        {
            auto& kind = tile->model[y&15][x&31];
            entry = &tile->rays[y&15][x&31];
            if(kind == model && entry->square == square)
            {
                s = entry->s;
                c = entry->c;
                return;
            }
            kind = uint8_t(model);
        }
    }
    const double rho = sqrt(square);
    const double angle = model == 1 ? rho : model == 2 ? 2*Asin(rho < 2 ? rho/2 : 1) : 2*Atan(rho/2);
    Angles(angle,s,c);
    s = rho > 1e-12 ? s/rho : 1;
    if(entry) *entry = {square,s,c};
}

} // namespace lens
} // namespace vsfm
