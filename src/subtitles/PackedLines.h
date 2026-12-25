#pragma once

// Packed lines: the lines of a script that start at about the same time, compressed together and carried inside one
// ordinary line, whose text is {\~vmoe~pack(method,size,data)}. The script stays an ASS file, which goes into
// Matroska as it is, and another renderer draws nothing for such a line. The method is zlib, zstd or xz. The piece
// says where its lines stand in the script, in lines "ReadOrder: n", which the script's reader takes (STS.cpp).
// docs/packed-lines.md says how packed lines are made and what each method is for.

#include <string>

namespace vsfm
{
    namespace pack
    {
        // why a packed line was not opened
        enum Result { kOpened, kNotKnown, kDamaged, kTooBig, kNoRoom, kNoMemory, kTooTight, kResults };

        // whether a line's text is a packed line: it begins with the tag
        bool Is(const wchar_t* text, size_t len);

        // Opens a packed line's piece: the lines it holds, as UTF-8 text. room: the bytes the script may still open
        // (Limits.h). method: the name the line gives, for telling the user of one this filter does not open.
        Result Open(const wchar_t* text, size_t len, unsigned long long room, std::string& piece, std::string& method);
    }
}
