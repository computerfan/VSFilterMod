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