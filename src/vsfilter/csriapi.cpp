/*
 *	Copyright (C) 2007 Niels Martin Hansen
 *	http://aegisub.net/
 *
 *  This Program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2, or (at your option)
 *  any later version.
 *
 *  This Program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with GNU Make; see the file COPYING.  If not, write to
 *  the Free Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
 *  http://www.gnu.org/copyleft/gpl.html
 *
 */

#include "stdafx.h"
#include <afxdlgs.h>
#include <atlpath.h>
#include <limits>
#include "VSFilter.h"
#include "..\DSUtil\text.h"
#include "..\subtitles\VobSubFile.h"
#include "..\subtitles\RTS.h"
#include "..\SubPic\MemSubPic.h"

#define CSRIAPI extern "C" __declspec(dllexport)
#define CSRI_OWN_HANDLES
typedef const char *csri_rend;
extern "C" struct csri_vsfilter_inst
{
    CRenderedTextSubtitle *rts;
    CCritSec *cs;
    CSize script_res;
    CSize screen_res;
    CRect video_rect;
    enum csri_pixfmt pixfmt;
    size_t readorder;
    double seen; // the latest time drawn, in seconds: a streamed line that ends before it has been shown
    bool libass;
};
typedef struct csri_vsfilter_inst csri_inst;
#include "csri.h"
#include "csri/stream.h"
#ifdef _VSMOD
static csri_rend csri_vsfilter = "vsfiltermod";
#else
static csri_rend csri_vsfilter = "vsfilter";
#endif
static csri_rend csri_vmod = "libass-vmod";
static csri_rend csri_libass = "libass"; // the same scripts, drawn by libass

// What an editor has no way to say, the setting for players says too
static void TakeSettings(csri_inst* inst, csri_rend* renderer)
{
    inst->rts->SetRenderer(inst->libass ? TextRenderer::Libass :
                           renderer == &csri_vmod ? TextRenderer::LibassVmod : TextRenderer::VSFilterMod);
    inst->rts->UseGpu(!!theApp.GetProfileInt(_T("General"), _T("GPU"), 0));
}

CSRIAPI csri_inst *csri_open_file(csri_rend *renderer, const char *filename, struct csri_openflag *flags)
{
    int namesize;
    wchar_t *namebuf;

    namesize = MultiByteToWideChar(CP_UTF8, 0, filename, -1, NULL, 0);
    if(!namesize)
        return 0;
    namesize++;
    namebuf = new wchar_t[namesize];
    MultiByteToWideChar(CP_UTF8, 0, filename, -1, namebuf, namesize);

    csri_inst *inst = new csri_inst();
    inst->cs = new CCritSec();
    inst->rts = new CRenderedTextSubtitle(inst->cs);
    inst->libass = renderer == &csri_libass;
    TakeSettings(inst, renderer);
    if(inst->rts->Open(CString(namebuf), DEFAULT_CHARSET))
    {
        delete[] namebuf;
        inst->readorder = 0;
        return inst;
    }
    else
    {
        delete[] namebuf;
        delete inst->rts;
        delete inst->cs;
        delete inst;
        return 0;
    }
}


CSRIAPI csri_inst *csri_open_mem(csri_rend *renderer, const void *data, size_t length, struct csri_openflag *flags)
{
    if(!data || !length || length > INT_MAX) return nullptr;
    csri_inst *inst = new csri_inst();
    inst->cs = new CCritSec();
    inst->rts = new CRenderedTextSubtitle(inst->cs);
    inst->libass = renderer == &csri_libass;
    TakeSettings(inst, renderer);
    // libass reads the original file in OnOpened. Native ASS parsing
    // can consume the caller's buffer directly until Open returns.
    CTextFile input;
    const CString name = _T("CSRI memory subtitles");
    if(!inst->libass && input.OpenMemory((const BYTE*)data, (int)length)
        ? inst->rts->Open(&input, DEFAULT_CHARSET, name)
        : inst->rts->Open((BYTE*)data, (int)length, DEFAULT_CHARSET, name))
    {
        inst->readorder = 0;
        return inst;
    }
    else
    {
        delete inst->rts;
        delete inst->cs;
        delete inst;
        return 0;
    }
}


CSRIAPI void csri_close(csri_inst *inst)
{
    if(!inst) return;

    delete inst->rts;
    delete inst->cs;
    delete inst;
}


CSRIAPI int csri_request_fmt(csri_inst *inst, const struct csri_fmt *fmt)
{
    if(!inst || !fmt) return -1;

    if(fmt->width == 0 || fmt->height == 0
       || fmt->width > (unsigned)(std::numeric_limits<int>::max)() / 4
       || fmt->height > (unsigned)(std::numeric_limits<int>::max)())
        return -1;

    // libass's pictures are drawn onto 32 bits only
    if(inst->libass && fmt->pixfmt != CSRI_F_BGR_ && fmt->pixfmt != CSRI_F_BGRA)
        return -1;

    // Check if pixel format is supported
    switch(fmt->pixfmt)
    {
    case CSRI_F_BGRA:
    case CSRI_F_BGR_:
    case CSRI_F_BGR:
    case CSRI_F_YUY2:
    case CSRI_F_YV12:
        inst->pixfmt = fmt->pixfmt;
        break;

    default:
        return -1;
    }
    inst->screen_res = CSize(fmt->width, fmt->height);
    inst->video_rect = CRect(0, 0, fmt->width, fmt->height);
    return 0;
}


CSRIAPI void csri_render(csri_inst *inst, struct csri_frame *frame, double time)
{
    if(!inst || !frame || !frame->planes[0]) return;

    CAutoLock lock(inst->cs); // no line is pushed or dropped meanwhile

    if(time > inst->seen) inst->seen = time;

    // CSRI does not tell the video's frame rate, which \shutter goes by: the script may ("VideoFPS")
    const double framerate = inst->rts->m_dVideoFPS > 0 ? inst->rts->m_dVideoFPS : 25.0;
    SubPicDesc spd;
    spd.w = inst->screen_res.cx;
    spd.h = inst->screen_res.cy;
    switch(inst->pixfmt)
    {
    case CSRI_F_BGRA:
        // A picture with alpha, as this filter's own subpictures are: the colours are multiplied by the opacity, and
        // alpha is how much of what lies behind shows, 255 where nothing is drawn. The host clears it to 0xFF000000.
        // (from Masaiki's fork of VSFilterMod, 3009b745 and effb5a7a)
        spd.type = MSP_RGBA;
        spd.bpp = 32;
        spd.bits = frame->planes[0];
        spd.pitch = frame->strides[0];
        break;

    case CSRI_F_BGR_:
        spd.type = MSP_RGB32;
        spd.bpp = 32;
        spd.bits = frame->planes[0];
        spd.pitch = frame->strides[0];
        break;

    case CSRI_F_BGR:
        spd.type = MSP_RGB24;
        spd.bpp = 24;
        spd.bits = frame->planes[0];
        spd.pitch = frame->strides[0];
        break;

    case CSRI_F_YUY2:
        spd.type = MSP_YUY2;
        spd.bpp = 16;
        spd.bits = frame->planes[0];
        spd.pitch = frame->strides[0];
        break;

    case CSRI_F_YV12:
        spd.type = MSP_YV12;
        spd.bpp = 12;
        spd.bits = frame->planes[0];
        spd.bitsU = frame->planes[1];
        spd.bitsV = frame->planes[2];
        spd.pitch = frame->strides[0];
        spd.pitchUV = frame->strides[1];
        break;

    default:
        // eh?
        return;
    }
    spd.vidrect = inst->video_rect;

    // to the nearest tick: cut off, a time that is a hair short of a line's start would lie before the line. (from Masaiki's
    // VSFilterMod, 206e4ea4)
    RECT bbox; // what was drawn on; the video stays where it is
    inst->rts->Render(spd, llround(vsfm::Bounded(time) * 10000000), framerate, bbox);
}

// Lines as they come out of a Matroska file (csri.stream.ass): the script opened is the file's header, and each packet
// holds "ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text", as CSubtitleInputPin takes them. (from
// Masaiki's fork of VSFilterMod, f0d0a98b)

static csri_inst *stream_init(csri_rend *renderer, const void *header, size_t headerlen, struct csri_openflag *flags)
{
    return csri_open_mem(renderer, header, headerlen, flags);
}

static void stream_push(csri_inst *inst, const void *packet, size_t packetlen, double pts_start, double pts_end)
{
    if(!inst || !packet || !packetlen || packetlen > INT_MAX) return;

    CAutoLock lock(inst->cs);

    CStringW str = UTF8To16(CStringA((LPCSTR)packet, (int)packetlen)).Trim();
    const size_t fields = inst->rts->m_sver >= 6 ? 10 : 9; // ASS2 has a margin more
    CAtlList<CStringW> sl;
    Explode(str, sl, L',', (int)fields);
    if(str.IsEmpty() || sl.GetCount() != fields) return;

    const int readorder = wcstol(sl.RemoveHead(), NULL, 10), layer = wcstol(sl.RemoveHead(), NULL, 10);
    const CString style(sl.RemoveHead()), actor(sl.RemoveHead());
    CRect margin;
    margin.left = wcstol(sl.RemoveHead(), NULL, 10);
    margin.right = wcstol(sl.RemoveHead(), NULL, 10);
    margin.top = margin.bottom = wcstol(sl.RemoveHead(), NULL, 10);
    if(fields == 10) margin.bottom = wcstol(sl.RemoveHead(), NULL, 10);
    const CString effect(sl.RemoveHead());
    const CStringW text = sl.RemoveHead();
    if(!text.IsEmpty())
        inst->rts->Add(text, true, (int)floor(pts_start * 1000 + 0.5), (int)floor(pts_end * 1000 + 0.5),
                       style, actor, effect, margin, layer, readorder);
}

// Drops the lines that have been shown, or all of them (at a seek, after which the file's come again)
static void stream_discard(csri_inst *inst, int all)
{
    if(!inst) return;

    CAutoLock lock(inst->cs);

    CRenderedTextSubtitle& rts = *inst->rts;
    CAtlArray<STSEntry> kept;
    for(size_t i = 0; !all && i < rts.GetCount(); i++)
        if(rts.GetAt(i).end >= inst->seen * 1000) kept.Add(rts.GetAt(i));
    if(all) inst->seen = 0;
    if(kept.GetCount() == rts.GetCount()) return;

    // (none for a moment, by which libass sees that its lines are no longer these)
    rts.RemoveAll();
    rts.CreateSegments();
    if(kept.IsEmpty()) return;
    rts.SetCount(kept.GetCount());
    for(size_t i = 0; i < kept.GetCount(); i++) rts.SetAt(i, kept[i]);
    rts.CreateSegments();
}

static struct csri_stream_ext csri_stream = { stream_init, stream_push, stream_discard };

CSRIAPI void *csri_query_ext(csri_rend *rend, csri_ext_id extname)
{
    return extname && !strcmp(extname, CSRI_EXT_STREAM_ASS) ? &csri_stream : 0;
}

// Get info for renderer
static struct csri_info csri_vsfilter_info =
{
#ifdef _DEBUG
#ifdef _VSMOD
    "vmoe-vsfiltermod_textsub_debug", // name
#else
    "vsfilter_textsub_debug", // name
#endif
    "2.39", // version (assumed version number, svn revision, patchlevel)
#else
#ifdef _VSMOD
    "vmoe-vsfiltermod_textsub", // name
#else
    "vsfilter_textsub", // name
#endif
    "2.39", // version (assumed version number, svn revision, patchlevel)
#endif
    // 2.38-0611 is base svn 611
    // 2.38-0611-1 is with clipfix and fax/fay patch
    // 2.38-0611-2 adds CSRI
    // 2.38-0611-3 fixes a bug in CSRI and adds fontcrash-fix and float-pos
    // 2.38-0611-4 fixes be1-dots and ugly-fade bugs and adds xbord/ybord/xshad/yshad/blur tags and extends be
    // 2.39 merges with guliverkli2 fork
#ifdef _VSMOD
    "VSFilterMod, Vmoe mod/TextSub (guliverkli2)", // longname
#else
    "VSFilter/TextSub (guliverkli2)", // longname
#endif
    "Gabest", // author
    "Copyright (c) 2003-2008 by Gabest and others" // copyright
};
// Not named after VSFilterMod, as it draws none of the mod's tags
static struct csri_info csri_libass_info =
{
#ifdef _DEBUG
    "libass_textsub_debug", // name
#else
    "libass_textsub", // name
#endif
    "0.17.5", // version (libass's)
    "libass/TextSub", // longname
    "libass contributors", // author
    "Copyright (c) 2006-2026 libass contributors" // copyright
};
static struct csri_info csri_vmod_info =
{
    "libass-vmod_textsub", "0.1.0", "libass-vmod/TextSub",
    "VSFilterMod and libass contributors", "Copyright (c) VSFilterMod and libass contributors"
};
CSRIAPI struct csri_info *csri_renderer_info(csri_rend *rend)
{
    if(rend == &csri_vmod) return &csri_vmod_info;
    return rend == &csri_libass ? &csri_libass_info : &csri_vsfilter_info;
}
// Every build of VSFilterMod is listed as vsfiltermod_textsub, so a host cannot tell
// them apart; this one has a name of its own (as pinterf's xy-VSFilter has), and is still found under the common one.
CSRIAPI csri_rend *csri_renderer_byname(const char *name, const char *specific)
{
    if(!name) return nullptr;
    csri_rend *rends[] = { &csri_vsfilter, &csri_libass, &csri_vmod };
#ifdef _VSMOD
    const char *common = "vsfiltermod_textsub";
#else
    const char *common = "vsfilter_textsub";
#endif
    for(int i = 0; i < _countof(rends); i++)
    {
        const struct csri_info *info = csri_renderer_info(rends[i]);
        if((!strcmp(name, info->name) || (i == 0 && !strcmp(name, common)) ||
            (rends[i] == &csri_vmod && !strcmp(name, "libass-vmod"))) && (!specific || !strcmp(specific, info->specific)))
            return rends[i];
    }
    return 0;
}
CSRIAPI csri_rend *csri_renderer_default()
{
    return &csri_vsfilter;
}
CSRIAPI csri_rend *csri_renderer_next(csri_rend *prev)
{
    return prev == &csri_vsfilter ? &csri_libass : prev == &csri_libass ? &csri_vmod : 0;
}
