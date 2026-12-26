#include "stdafx.h"
#include <new.h>
#include <new>
#include "Refused.h"
#include "BigBlocks.h"

namespace vsfm
{
    static volatile LONG s_refused = 0;

    long Refused() { return s_refused; }
    void NoteRefused() { InterlockedIncrement(&s_refused); }

    void NoteThrown()
    {
        try { throw; }
        catch(const std::bad_alloc&) { NoteRefused(); }
        catch(CMemoryException* e)
        {
            e->Delete();
            NoteRefused();
        }
        catch(...) {}
    }

#ifndef _DLL // a runtime of this DLL's own: its handler is asked for no other program's memory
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
