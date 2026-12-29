#include "stdafx.h"
#ifdef _MSC_VER
#include <new.h>
#endif
#include <new>
#include "Refused.h"
#include "BigBlocks.h"

namespace vsfm
{
#ifdef VMOD_PORTABLE
    static std::atomic<LONG> s_refused{0};
    long Refused() { return s_refused.load(std::memory_order_relaxed); }
    void NoteRefused() { s_refused.fetch_add(1, std::memory_order_relaxed); }
#else
    static volatile LONG s_refused = 0;

    long Refused() { return s_refused; }
    void NoteRefused() { InterlockedIncrement(&s_refused); }
#endif

    void NoteThrown()
    {
        try { throw; }
        catch(const std::bad_alloc&) { NoteRefused(); }
#ifndef VMOD_PORTABLE
        catch(CMemoryException* e)
        {
            e->Delete();
            NoteRefused();
        }
#endif
        catch(...) {}
    }

#if !defined(_DLL) && defined(_MSC_VER) // a runtime of this DLL's own: its handler is asked for no other program's memory
    // malloc, realloc and new come here when the heap has nothing for them. The idle blocks kept for the next frame go
    // back first, and the request is made again.
    static int __cdecl OnRefused(size_t)
    {
        if(BigGiveBack()) return 1;
        NoteRefused();
        return 0; // malloc gives NULL, new throws
    }

    static const struct Listen
    {
        Listen()
        {
            _set_new_handler(OnRefused);
            _set_new_mode(1); // for malloc as well as for new
        }
    } s_listen;
#endif
}
