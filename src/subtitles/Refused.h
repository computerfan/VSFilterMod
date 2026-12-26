// Memory that Windows would not give.
//
// A letter, a glow or a clip for which there is no memory is left out of the frame, and a player goes on with the next
// frame. A film that is being encoded keeps the hole. So every refusal is counted here, wherever it happens: whoever
// draws a frame that must be whole compares the count before and after, and draws it again.
#pragma once

namespace vsfm
{
    // how often so far, by any thread, for any script
    long Refused();
    // one that does not go through malloc or new: a font, an outline
    void NoteRefused();
    // in a catch block: notes the exception if it tells of memory
    void NoteThrown();
}
