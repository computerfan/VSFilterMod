#pragma once

// Only lines already checked for scene tags can enter this table. An
// override program retains a cursor into the string it parsed.
template<class Program> struct DrawingHint
{
    CStringW text;
    int offset = 0; // -1 for an unsupported literal, 0 for a miss
    int writer = -1;
    std::unique_ptr<Program> script;

    bool Matches(const CStringW& line) const
    {
#ifdef VMOD_PORTABLE
        // SubtitleString copies its storage. Equal text can have different addresses.
        return text == line;
#else
        // Holding the ATL copy keeps its shared buffer alive, even across replacements.
        return (LPCWSTR)text == (LPCWSTR)line;
#endif
    }

    const Program* Get(const CStringW& line, int j, int start, Program& local)
    {
        // Modulo collisions have a single writer. Other workers must not
        // even read that writer's string while it is being replaced.
        if(start <= 0 || start >= line.GetLength()) return nullptr;
        if(writer != j)
            return local.Read(line,true) && local.p == (LPCWSTR)line + start ? &local : nullptr;
        if(!offset || !Matches(line))
        {
            offset = 0;
            text = line;
            if(!script) script.reset(new Program);
            // Only publish a hit when the earlier scene scan and the
            // parser agree, relative to the buffer the parser actually read.
            if(!script->Read(text,true))
            {
                script.reset();
                offset = -1;
            }
            else if(script->p == (LPCWSTR)text + start) offset = start;
            else script.reset();
        }
        return offset == start ? script.get() : nullptr;
    }
};
