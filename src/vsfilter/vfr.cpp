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

#include "vfr.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <string.h>
#include <atlconv.h>
#include <atlpath.h>

// Timecode files of version 1 (rates of stretches of frames) and version 2 (the time of every frame). What is wrong in one is
// found while it is read, not in the frames (from Masaiki, xy-VSFilter 0e065f8).

namespace
{

// the next line that says something: comments begin with a #, also behind a value
bool NextLine(std::istream& file, std::istringstream& line)
{
    std::string text;
    while(std::getline(file, text))
    {
        const size_t hash = text.find('#');
        if(hash != std::string::npos) text.erase(hash);
        const size_t start = text.find_first_not_of(" \t\r");
        if(start == std::string::npos) continue;
        line.clear();
        line.str(text.substr(start));
        return true;
    }
    return false;
}

double Number(std::istringstream& line)
{
    double value;
    if(!(line >> value) || !std::isfinite(value)) throw std::invalid_argument("no number");
    return value;
}

// Works with seconds per frame here instead of fps since that's more natural for the translation we're doing
double SecondsPerFrame(std::istringstream& line)
{
    const double fps = Number(line);
    if(!(fps > 0) || !std::isfinite(1 / fps)) throw std::invalid_argument("no frame rate");
    return 1 / fps;
}

}

class TimecodesV1 : public VFRTranslator
{
private:
    // they lie one after another from frame 0 to INT_MAX: those of the file, and between them the default rate
    struct FrameRateSection
    {
        int start_frame;
        int end_frame;
        double start_time;
        double spf;
    };
    std::vector<FrameRateSection> sections;

public:
    virtual double TimeStampFromFrameNumber(int n)
    {
        if(n < 0) return 0.0;
        const auto sect = std::lower_bound(sections.begin(), sections.end(), n,
            [](const FrameRateSection& s, int frame) { return s.end_frame < frame; });
        return sect->start_time + (n - sect->start_frame) * sect->spf;
    }

    TimecodesV1(std::istream& file)
    {
        std::istringstream line;
        std::string word;
        if(!NextLine(file, line) || !(line >> word) || _stricmp(word.c_str(), "Assume"))
            throw std::invalid_argument("no default frame rate");
        const double default_spf = SecondsPerFrame(line);

        int frame = 0;
        double time = 0.0;
        while(NextLine(file, line))
        {
            int start, end;
            char comma[2];
            if(!(line >> start >> comma[0] >> end >> comma[1]) || comma[0] != ',' || comma[1] != ',' ||
               start < frame || end < start || end == INT_MAX)
                throw std::invalid_argument("a section that cannot be");
            const double spf = SecondsPerFrame(line);
            if(start > frame)
            {
                sections.push_back({ frame, start - 1, time, default_spf });
                time += (start - frame) * default_spf;
            }
            sections.push_back({ start, end, time, spf });
            frame = end + 1;
            time += (frame - start) * spf;
        }
        sections.push_back({ frame, INT_MAX, time, default_spf });
    }

};


class TimecodesV2 : public VFRTranslator
{
private:
    std::vector<double> timestamps;

public:
    virtual double TimeStampFromFrameNumber(int n)
    {
        if(n < 0) return 0.0;
        if(n < (int)timestamps.size()) return timestamps[n];
        // the file ends before the clip: on with the length of its last frame
        const int last = (int)timestamps.size() - 1;
        return timestamps[last] + (n - last) * (timestamps[last] - timestamps[last - 1]);
    }

    TimecodesV2(std::istream& file)
    {
        timestamps.reserve(8192); // should be enough for most cases
        std::istringstream line;
        while(NextLine(file, line)) timestamps.push_back(Number(line) / 1000);
        if(timestamps.size() < 2) throw std::invalid_argument("no times");
    }

};


VFRTranslator *GetVFRTranslator(const char *vfrfile)
{
    int size = MultiByteToWideChar(CP_UTF8, 0, vfrfile, -1, nullptr, 0);
    std::vector<wchar_t> name(size + 1);
    MultiByteToWideChar(CP_UTF8, 0, vfrfile, -1, name.data(), size);
    if (!PathFileExistsW(name.data()))
    {
        size = MultiByteToWideChar(CP_ACP, 0, vfrfile, -1, nullptr, 0);
        name.assign(size + 1, 0);
        MultiByteToWideChar(CP_ACP, 0, vfrfile, -1, name.data(), size);
    }

    std::ifstream file(name.data());
    std::string header, format, version;
    if(!std::getline(file, header)) return nullptr;
    if(!header.compare(0, 3, "\xEF\xBB\xBF")) header.erase(0, 3);
    // "# timecode format v2", or "# timestamp format v2", its newer name
    std::istringstream words(header);
    std::string mark, kind;
    if(!(words >> mark >> kind >> format >> version) || mark != "#" || _stricmp(format.c_str(), "format") ||
       (_stricmp(kind.c_str(), "timecode") && _stricmp(kind.c_str(), "timestamp")))
        return nullptr;
    try
    {
        if(!_stricmp(version.c_str(), "v1")) return new TimecodesV1(file);
        if(!_stricmp(version.c_str(), "v2")) return new TimecodesV2(file);
    }
    catch(const std::invalid_argument&) {}
    return nullptr;
}
