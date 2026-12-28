/*
 * VFR translation functions for OverLua
 *
 * (C) 2003-2006 Gabest
 * (C) 2006-2010 see AUTHORS
 *
 * This file is part of mplayerc.
 *
 * Mplayerc is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * Mplayerc is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#ifndef VFR_H
#define VFR_H

#include <math.h>

// The time of frame n in units of 100 ns, to the nearest. A clip of num frames in den seconds is counted in whole numbers, so
// that a line which starts on a frame is there with it. named: the rate the user gave, 0 or less without one; one that is the
// clip's own as far as a float can hold it is the clip's own
inline long long TicksOfFrame(int n, float named, long long num, long long den)
{
    const bool known = num > 0 && den > 0;
    if(known && num <= (1LL << 39) && den <= (1LL << 32) && (!(named > 0) || named == (float)num / den))
    {
        const long long at = n * den; // seconds, times num
        return at / num * 10000000 + (at % num * 10000000 + num / 2) / num;
    }
    const double fps = named > 0 ? named : known ? (double)num / den : 0;
    return fps > 0 ? llround(10000000.0 * n / fps) : 0;
}

class VFRTranslator
{
public:
    virtual ~VFRTranslator() {}
    virtual double TimeStampFromFrameNumber(int n) = 0; // in seconds
    // The same in the units of REFERENCE_TIME, rounded: a time a hair below a whole one would fall before a line that begins there
    long long TicksFromFrameNumber(int n) { return llround(10000000 * TimeStampFromFrameNumber(n)); }
};

// NULL: the file is not there, or is no timecode file of version 1 or 2, or something in it cannot be
VFRTranslator *GetVFRTranslator(const char *vfrfile);

#endif