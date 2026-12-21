/*
    Copyright 2007  Niels Martin Hansen

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with this program; if not, write to the Free Software Foundation, Inc.,
    51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

    Contact:
    E-mail: <jiifurusu@gmail.com>
    IRC: jfs in #aegisub on irc.rizon.net

 */

#pragma once

#ifdef _OPENMP
#include <omp.h>
#endif
#include <math.h>
#include <vector>
#include "Parallel.h"

// accum / divisor for 0 <= accum < 2^31, exactly, without a division per pixel
struct ExactDivider
{
    int d; double inv;
    explicit ExactDivider(int divisor) : d(divisor), inv(1.0 / divisor) {}
    int operator()(int accum) const
    {
        int q = (int)(accum * inv);
        if (q * d > accum) q--;
        else if ((q + 1) * d <= accum) q++;
        return q;
    }
};

// Filter an image in horizontal direction with a one-dimensional filter
// PixelDist is the distance in bytes between pixels. Taps that fall off a row wrap around to its other end.
// Each row is summed tap by tap into a buffer of integer sums (the same sums as tap by tap per pixel); bands of rows
// go to several threads.
template<ptrdiff_t PixelDist>
void SeparableFilterX(unsigned char *src, unsigned char *dst, int width, int height, ptrdiff_t stride, int *kernel, int kernel_size, int divisor, int direction)
{
    const ExactDivider div(divisor);
    const int r = kernel_size / 2;
    vsfm::ParallelRows(height, width * (direction == 2 ? 1 : kernel_size), [&](int y0, int y1)
    {
    std::vector<int> acc(width);
    for(int y = y0; y < y1; y++)
    {
        const unsigned char *in = src + y * stride;
        unsigned char *out = dst + y * stride;
        if (direction == 2)
        {
            int ksum = 0;
            for(int k = 0; k < kernel_size; k++) ksum += kernel[k];
            for(int x = 0; x < width; x++) acc[x] = in[x * PixelDist] * ksum;
        }
        else
        {
            for(int x = 0; x < width; x++) acc[x] = 0;
            for(int k = 0; k < kernel_size; k++)
            {
                const int off = k - r, kv = kernel[k];
                const int xa = off < 0 ? min(-off, width) : 0, xb = off > 0 ? max(width - off, 0) : width;
                for(int x = 0; x < xa; x++) acc[x] += in[(x + off + width) * PixelDist] * kv;
                const unsigned char *p = in + off * PixelDist;
                for(int x = xa; x < xb; x++) acc[x] += p[x * PixelDist] * kv;
                for(int x = xb; x < width; x++) acc[x] += in[(x + off - width) * PixelDist] * kv;
            }
        }
        for(int x = 0; x < width; x++)
        {
            int v = div(acc[x]);
            if(v > 255) v = 255;
            if(v < 0) v = 0;
            out[x * PixelDist] = (unsigned char)v;
        }
    }
    });
}


// Filter an image in vertical direction with a one-dimensional filter
// This one templated with PixelWidth since the channel interlacing is horizontal only,
// filtering once vertically will automatically catch all channels.
// (Width must be multiplied by pixel width for that to happen though.)
// Rows are summed whole, tap by tap, so memory is read along rows; bands of rows go to several threads.
template<ptrdiff_t PixelDist>
void SeparableFilterY(unsigned char *src, unsigned char *dst, int width, int height, ptrdiff_t stride, int *kernel, int kernel_size, int divisor, int direction)
{
    const ExactDivider div(divisor);
    const int r = kernel_size / 2;
    vsfm::ParallelRows(height, width * (direction == 1 ? 1 : kernel_size), [&](int y0, int y1)
    {
    std::vector<int> acc(width);
    for(int y = y0; y < y1; y++)
    {
        for(int x = 0; x < width; x++) acc[x] = 0;
        for(int k = 0; k < kernel_size; k++)
        {
            int yy = y;
            if (direction != 1)
            {
                yy = y + k - r;
                if (yy < 0) yy += height;
                if (yy >= height) yy -= height;
            }
            const unsigned char *p = src + yy * stride;
            const int kv = kernel[k];
            for(int x = 0; x < width; x++) acc[x] += p[x * PixelDist] * kv;
        }
        unsigned char *out = dst + y * stride;
        for(int x = 0; x < width; x++)
        {
            int v = div(acc[x]);
            if(v > 255) v = 255;
            if(v < 0) v = 0;
            out[x * PixelDist] = (unsigned char)v;
        }
    }
    });
}


static inline double NormalDist(double sigma, double x)
{
    if(sigma <= 0 && x == 0) return 1;
    else if(sigma <= 0) return 0;
    else return exp(-(x * x) / (2 * sigma * sigma)) / (sigma * sqrt(2 * 3.1415926535));
}


struct GaussianKernel
{
    int *kernel;
    int width;
    int divisor;
    inline GaussianKernel(double sigma)
    {
        width = (int)(sigma * 3 + 0.5) | 1; // binary-or with 1 to make sure the number is odd
        if(width < 3) width = 3;
        kernel = DNew int[width];
        kernel[width/2] = (int)(NormalDist(sigma, 0) * 255);
        divisor = kernel[width/2];
        for(int x = width / 2 - 1; x >= 0; x--)
        {
            int val = (int)(NormalDist(sigma, width / 2 - x) * 255 + 0.5);
            divisor += val * 2;
            kernel[x] = val;
            kernel[width - x - 1] = val;
        }
    }
    inline ~GaussianKernel()
    {
        delete[] kernel;
    }
};