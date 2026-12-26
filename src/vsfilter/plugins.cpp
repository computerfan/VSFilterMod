/*
 *	Copyright (C) 2003-2006 Gabest
 *	http://www.gabest.org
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

#include <string>
#include <utility>
#include "stdafx.h"
#include <afxdlgs.h>
#include <atlpath.h>
#include <atlconv.h>
#include "resource.h"
#include "..\subtitles\VobSubFile.h"
#include "..\subtitles\RTS.h"
#include "..\subtitles\Refused.h"
#include "..\SubPic\MemSubPic.h"
#include "vfr.h"

#include <memory>

std::unique_ptr<wchar_t[]> Utf8ToWideChar(const char* s_ansi)
{
    const size_t wchars_count = MultiByteToWideChar(CP_UTF8, 0, s_ansi, -1, NULL, 0);
    const size_t bufsize = wchars_count + 1;
    auto w_string = std::make_unique<wchar_t[]>(bufsize);
    MultiByteToWideChar(CP_UTF8, 0, s_ansi, -1, w_string.get(), (int)bufsize);
    return w_string;
}

// A file name from an AviSynth script, in the system's ANSI code page as AviSynth and the file functions read it (not
// the thread's, which a process started with another locale has)
CString AnsiFileName(const char* fn)
{
    const int n = MultiByteToWideChar(CP_ACP, 0, fn, -1, NULL, 0);
    if(n <= 1) return CString();
    CString s;
    MultiByteToWideChar(CP_ACP, 0, fn, -1, s.GetBuffer(n), n);
    s.ReleaseBuffer();
    return s;
}

// The matrix of a video for a script that leaves the choice to it ("YCbCr Matrix: None"): what the frame says in
// _Matrix (-1: nothing), else what videos of its size mostly have. From Asd-g, 9b4701f3; a frame 3840 wide counts as
// UHD here even when it is cropped lower than 2160.
int DetectMatrix(int isoValue, int width, int height)
{
    switch (isoValue)
    {
    case 1: return YCbCrMatrix_BT709;
    case 5:
    case 6: return YCbCrMatrix_BT601;
    case 9:
    case 10: return YCbCrMatrix_BT2020;
    default: break;
    }

    if (height >= 2160 || width >= 3840)
        return YCbCrMatrix_BT2020;
    else if (height >= 720 || width >= 1280)
        return YCbCrMatrix_BT709;

    return YCbCrMatrix_BT601;
}

// The range from a frame's _ColorRange: 0 is full, 1 and nothing (-1) are limited
int DetectRange(int isoValue)
{
    return (isoValue == 0) ? YCbCrRange_PC : YCbCrRange_TV;
}

//
// Generic interface
//

namespace Plugin
{

// A frame of a film that is being encoded has to be whole. One for which there was not enough memory lacks a letter or
// a glow: it is thrown away and drawn again, after longer and longer pauses, for half a minute at the most.
class Whole
{
    ULONGLONG m_began;
    DWORD m_pause;
    long m_was;

public:
    Whole() : m_began(GetTickCount64()), m_pause(25), m_was(vsfm::Refused()) {}
    // since the last call of Again, or since the beginning
    bool Is() const { return vsfm::Refused() == m_was; }
    // waits, for another program to let go of its memory; false: that was long enough
    bool Again()
    {
        if(GetTickCount64() - m_began >= 30000) return false;
        Sleep(m_pause);
        m_pause = min(m_pause * 2, (DWORD)3000);
        m_was = vsfm::Refused();
        return true;
    }
};

class CFilter : public CAMThread, public CCritSec
{
private:
    CString m_fn;

protected:
    float m_fps;
    CCritSec m_csSubLock;
    CComPtr<ISubPicQueue> m_pSubPicQueue;
    CComPtr<ISubPicProvider> m_pSubPicProvider;
    DWORD_PTR m_SubPicProviderId;

    CSimpleTextSubtitle::YCbCrMatrix m_script_selected_yuv;
    CSimpleTextSubtitle::YCbCrRange m_script_selected_range;
    bool m_video_matrix_wanted; // the script says "YCbCr Matrix: None", and the video has not been asked yet

public:
    CFilter() : m_fps(-1), m_SubPicProviderId(0), m_script_selected_yuv(CSimpleTextSubtitle::YCbCrMatrix_AUTO),
        m_script_selected_range(CSimpleTextSubtitle::YCbCrRange_AUTO), m_video_matrix_wanted(false)
    {
        CAMThread::Create();
    }

    // A script that names its matrix keeps it, and one that names none is drawn with BT.601 as VSFilter always drew:
    // only "YCbCr Matrix: None" follows the video. Asked before the first picture is drawn, which fixes the matrix.
    bool WantsVideoMatrix()
    {
        CAutoLock cAutoLock(this);
        return m_video_matrix_wanted;
    }
    // matrix: the frame's _Matrix, range: its _ColorRange, -1 where it has none (reading them is from Asd-g, 9b4701f3)
    void SetVideoMatrix(int matrix, int range, int width, int height)
    {
        CAutoLock cAutoLock(this);
        if(!m_video_matrix_wanted) return;
        m_video_matrix_wanted = false;
        m_script_selected_yuv = static_cast<CSimpleTextSubtitle::YCbCrMatrix>(DetectMatrix(matrix, width, height));
        m_script_selected_range = static_cast<CSimpleTextSubtitle::YCbCrRange>(DetectRange(range));
    }
    virtual ~CFilter()
    {
        CAMThread::CallWorker(0);
    }

    CString GetFileName()
    {
        CAutoLock cAutoLock(this);
        return m_fn;
    }
    void SetFileName(CString fn)
    {
        CAutoLock cAutoLock(this);
        m_fn = fn;
    }

    bool Render(SubPicDesc& dst, REFERENCE_TIME rt, float fps)
    {
        if(!m_pSubPicProvider)
            return(false);

        CSize size(dst.w, dst.h);

        if(!m_pSubPicQueue)
        {
            CComPtr<ISubPicAllocator> pAllocator = new CMemSubPicAllocator(dst.type, size, m_script_selected_yuv, m_script_selected_range);

            HRESULT hr;
            if(!(m_pSubPicQueue = new CSubPicQueueNoThread(pAllocator, &hr)) || FAILED(hr))
            {
                m_pSubPicQueue = NULL;
                return(false);
            }
        }

        if(m_SubPicProviderId != (DWORD_PTR)(ISubPicProvider*)m_pSubPicProvider)
        {
            m_pSubPicQueue->SetSubPicProvider(m_pSubPicProvider);
            m_SubPicProviderId = (DWORD_PTR)(ISubPicProvider*)m_pSubPicProvider;
        }

        CComPtr<ISubPic> pSubPic;
        if(!m_pSubPicQueue->LookupSubPic(rt, pSubPic))
            return(false);

        CRect r;
        pSubPic->GetDirtyRect(r);

        if(dst.type == MSP_RGB32 || dst.type == MSP_RGB24 || dst.type == MSP_RGB16 || dst.type == MSP_RGB15)
            dst.h = -dst.h;

        pSubPic->AlphaBlt(r, r, &dst);

        return(true);
    }

    // opens a file. Without the memory for it there is none open: vsfm::Refused() tells why
    template<class F> void TryOpen(F open)
    {
        try { open(); }
        catch(...)
        {
            vsfm::NoteThrown();
            m_pSubPicProvider = NULL;
        }
    }

    // the picture kept for the frame drawn last may lack something
    void Forget()
    {
        m_pSubPicQueue = NULL;
        m_SubPicProviderId = 0;
    }

    // Draw straight into an RGB32 frame, as the CSRI renderer in Aegisub does, instead of into
    // a transparent subpicture that is then alpha-blitted: \blend modes then mix with the video.
    // AviSynth keeps RGB frames bottom-up, so the rows are walked from the last one up.
    bool RenderDirect(SubPicDesc& dst, REFERENCE_TIME rt, float fps)
    {
        if(!m_pSubPicProvider)
            return(false);

        SubPicDesc spd = dst;
        spd.bits = (BYTE*)dst.bits + (ptrdiff_t)(dst.h - 1) * dst.pitch;
        spd.pitch = -dst.pitch;
        spd.vidrect = CRect(0, 0, dst.w, dst.h);

        RECT bbox;
        if(FAILED(m_pSubPicProvider->Lock()))
            return(false);
        HRESULT hr = m_pSubPicProvider->Render(spd, rt, fps, bbox);
        m_pSubPicProvider->Unlock();
        return(SUCCEEDED(hr));
    }

    DWORD ThreadProc()
    {
        SetThreadPriority(m_hThread, THREAD_PRIORITY_LOWEST);

        CAtlArray<HANDLE> handles;
        handles.Add(GetRequestHandle());

        CString fn = GetFileName();
        CFileStatus fs;
        fs.m_mtime = 0;
        CFileGetStatus(fn, fs);

        while(1)
        {
            DWORD i = WaitForMultipleObjects(handles.GetCount(), handles.GetData(), FALSE, 1000);

            if(WAIT_OBJECT_0 == i)
            {
                Reply(S_OK);
                break;
            }
            else if(WAIT_OBJECT_0 + 1 >= i && i <= WAIT_OBJECT_0 + handles.GetCount())
            {
                if(FindNextChangeNotification(handles[i - WAIT_OBJECT_0]))
                {
                    CFileStatus fs2;
                    fs2.m_mtime = 0;
                    CFileGetStatus(fn, fs2);

                    if(fs.m_mtime < fs2.m_mtime)
                    {
                        fs.m_mtime = fs2.m_mtime;

                        if(CComQIPtr<ISubStream> pSubStream = m_pSubPicProvider)
                        {
                            CAutoLock cAutoLock(&m_csSubLock);
                            pSubStream->Reload();
                        }
                    }
                }
            }
            else if(WAIT_TIMEOUT == i)
            {
                CString fn2 = GetFileName();

                if(fn != fn2)
                {
                    CPath p(fn2);
                    p.RemoveFileSpec();
                    HANDLE h = FindFirstChangeNotification(p, FALSE, FILE_NOTIFY_CHANGE_LAST_WRITE);
                    if(h != INVALID_HANDLE_VALUE)
                    {
                        fn = fn2;
                        handles.SetCount(1);
                        handles.Add(h);
                    }
                }
            }
            else // if(WAIT_ABANDONED_0 == i || WAIT_FAILED == i)
            {
                break;
            }
        }

        m_hThread = 0;

        for(ptrdiff_t i = 1; i < handles.GetCount(); i++)
            FindCloseChangeNotification(handles[i]);

        return 0;
    }
};

class CVobSubFilter : virtual public CFilter
{
public:
    CVobSubFilter(CString fn = _T(""))
    {
        if(!fn.IsEmpty()) TryOpen([&] { Open(fn); });
    }

    bool Open(CString fn)
    {
        SetFileName(_T(""));
        m_pSubPicProvider = NULL;

        if(CVobSubFile* vsf = new CVobSubFile(&m_csSubLock))
        {
            m_pSubPicProvider = (ISubPicProvider*)vsf;
            if(vsf->Open(CString(fn))) SetFileName(fn);
            else m_pSubPicProvider = NULL;
        }

        return !!m_pSubPicProvider;
    }
};

class CTextSubFilter : virtual public CFilter
{
    int m_CharSet;

protected:
    CRenderedTextSubtitle* m_rts; // the script, when it is one
    bool m_libass; // drawn by libass

public:
    // hdr, the brightest light of the script in cd/m2, 203 (SDR white) or more: the HDR pass, which holds the light of
    // the lines beyond SDR white, as a part of hdr - 203; below 0: the occluder pass; 0: an ordinary render. Gives what
    // is wrong with it, or NULL
    const char* SetHdrPass(float hdr)
    {
        if(!(hdr > 0 || hdr < 0)) return NULL;
        if(hdr > 0 && hdr < kSdrWhite)
            return "hdr is the brightest light of the script in cd/m2: 203 or more (below 0: the occluder pass)";
        if(!m_rts) return "hdr needs an ASS/SSA/SRT script";
        // at 203 no line has light beyond white: all cover and none shines, as in the occluder pass
        m_rts->m_hdrPass = hdr > kSdrWhite ? hdr / kSdrWhite : -1;
        return NULL;
    }

    CTextSubFilter(CString fn = _T(""), int CharSet = DEFAULT_CHARSET, float fps = -1, bool libass = false)
        : m_CharSet(CharSet), m_rts(NULL), m_libass(libass)
    {
        m_fps = fps;
        if(!fn.IsEmpty()) TryOpen([&] { Open(fn, CharSet); });
    }

    int GetCharSet()
    {
        return(m_CharSet);
    }

    bool Open(CString fn, int CharSet = DEFAULT_CHARSET)
    {
        SetFileName(_T(""));
        m_pSubPicProvider = NULL;

        if(!m_pSubPicProvider)
        {
            if(CRenderedTextSubtitle* rts = new CRenderedTextSubtitle(&m_csSubLock))
            {
                rts->UseLibass(m_libass);
                m_pSubPicProvider = (ISubPicProvider*)rts;
                if(rts->Open(CString(fn), CharSet))
                {
                    SetFileName(fn);
                    m_rts = rts;
                    m_script_selected_yuv = rts->m_eYCbCrMatrix;
                    m_script_selected_range = rts->m_eYCbCrRange;
                    m_video_matrix_wanted = rts->m_fYCbCrNone;
                }
                else m_pSubPicProvider = NULL;
            }
        }

        return !!m_pSubPicProvider;
    }
};

//
// VirtualDub new plugin interface sdk 1.1
//
namespace VirtualDubNew
{
#include <vd2\plugin\vdplugin.h>
#include <vd2\plugin\vdvideofilt.h>

class CVirtualDubFilter : virtual public CFilter
{
public:
    CVirtualDubFilter() {}
    virtual ~CVirtualDubFilter() {}

    virtual int RunProc(const VDXFilterActivation* fa, const VDXFilterFunctions* ff)
    {
        SubPicDesc dst;
        dst.type = MSP_RGB32;
        dst.w = fa->src.w;
        dst.h = fa->src.h;
        dst.bpp = 32;
        dst.pitch = fa->src.pitch;
        dst.bits = (LPVOID)fa->src.data;

        Render(dst, 10000i64 * fa->pfsi->lSourceFrameMS, (float)1000 / fa->pfsi->lMicrosecsPerFrame);

        return 0;
    }

    virtual long ParamProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff)
    {
        fa->dst.offset	= fa->src.offset;
        fa->dst.modulo	= fa->src.modulo;
        fa->dst.pitch	= fa->src.pitch;

        return 0;
    }

    virtual int ConfigProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff, VDXHWND hwnd) = 0;
    virtual void StringProc(const VDXFilterActivation* fa, const VDXFilterFunctions* ff, char* str) = 0;
    virtual bool FssProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff, char* buf, int buflen) = 0;
};

class CVobSubVirtualDubFilter : public CVobSubFilter, public CVirtualDubFilter
{
public:
    CVobSubVirtualDubFilter(CString fn = _T(""))
        : CVobSubFilter(fn) {}

    int ConfigProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff, VDXHWND hwnd)
    {
        AFX_MANAGE_STATE(AfxGetStaticModuleState());

        CFileDialog fd(TRUE, NULL, GetFileName(), OFN_EXPLORER | OFN_ENABLESIZING | OFN_HIDEREADONLY,
                       _T("VobSub files (*.idx;*.sub)|*.idx;*.sub||"), CWnd::FromHandle((HWND)hwnd), 0);

        if(fd.DoModal() != IDOK) return 1;

        return Open(fd.GetPathName()) ? 0 : 1;
    }

    void StringProc(const VDXFilterActivation* fa, const VDXFilterFunctions* ff, char* str)
    {
        sprintf(str, " (%s)", !GetFileName().IsEmpty() ? static_cast<const char*>(CStringA(GetFileName())) : " (empty)");
    }

    bool FssProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff, char* buf, int buflen)
    {
        CStringA fn(GetFileName());
        fn.Replace("\\", "\\\\");
        _snprintf(buf, buflen, "Config(\"%s\")", static_cast<const char*>(fn));
        return(true);
    }
};

class CTextSubVirtualDubFilter : public CTextSubFilter, public CVirtualDubFilter
{
public:
    CTextSubVirtualDubFilter(CString fn = _T(""), int CharSet = DEFAULT_CHARSET)
        : CTextSubFilter(fn, CharSet) {}

    int ConfigProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff, VDXHWND hwnd)
    {
        AFX_MANAGE_STATE(AfxGetStaticModuleState());

        /* off encoding changing */
#ifndef _DEBUG
        const TCHAR formats[] = _T("TextSub files (*.sub;*.srt;*.smi;*.ssa;*.ass;*.xss;*.psb;*.txt)|*.sub;*.srt;*.smi;*.ssa;*.ass;*.xss;*.psb;*.txt||");
        CFileDialog fd(TRUE, NULL, GetFileName(), OFN_EXPLORER | OFN_ENABLESIZING | OFN_HIDEREADONLY | OFN_ENABLETEMPLATE | OFN_ENABLEHOOK,
                       formats, CWnd::FromHandle((HWND)hwnd), sizeof(OPENFILENAME));
        //OPENFILENAME_SIZE_VERSION_400 /*0*/);
        UINT_PTR CALLBACK OpenHookProc(HWND hDlg, UINT uiMsg, WPARAM wParam, LPARAM lParam);

        fd.m_pOFN->hInstance = AfxGetResourceHandle();
        fd.m_pOFN->lpTemplateName = MAKEINTRESOURCE(IDD_TEXTSUBOPENTEMPLATE);
        fd.m_pOFN->lpfnHook = (LPOFNHOOKPROC)OpenHookProc;
        fd.m_pOFN->lCustData = (LPARAM)DEFAULT_CHARSET;
#else
        const TCHAR formats[] = _T("TextSub files (*.sub;*.srt;*.smi;*.ssa;*.ass;*.xss;*.psb;*.txt)|*.sub;*.srt;*.smi;*.ssa;*.ass;*.xss;*.psb;*.txt||");
        CFileDialog fd(TRUE, NULL, GetFileName(), OFN_ENABLESIZING | OFN_HIDEREADONLY,
                       formats, CWnd::FromHandle((HWND)hwnd), sizeof(OPENFILENAME));
#endif
        if(fd.DoModal() != IDOK) return 1;

        return Open(fd.GetPathName(), fd.m_pOFN->lCustData) ? 0 : 1;
    }

    void StringProc(const VDXFilterActivation* fa, const VDXFilterFunctions* ff, char* str)
    {
        if(!GetFileName().IsEmpty()) sprintf(str, " (%s, %d)", static_cast<const char*>(CStringA(GetFileName())), GetCharSet());
        else sprintf(str, " (empty)");
    }

    bool FssProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff, char* buf, int buflen)
    {
        CStringA fn(GetFileName());
        fn.Replace("\\", "\\\\");
        _snprintf(buf, buflen, "Config(\"%s\", %d)", static_cast<const char*>(fn), GetCharSet());
        return(true);
    }
};

int vobsubInitProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff)
{
    return !(*(CVirtualDubFilter**)fa->filter_data = new CVobSubVirtualDubFilter());
}

int textsubInitProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff)
{
    return !(*(CVirtualDubFilter**)fa->filter_data = new CTextSubVirtualDubFilter());
}

void baseDeinitProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff)
{
    CVirtualDubFilter* f = *(CVirtualDubFilter**)fa->filter_data;
    if(f) delete f, f = NULL;
}

int baseRunProc(const VDXFilterActivation* fa, const VDXFilterFunctions* ff)
{
    CVirtualDubFilter* f = *(CVirtualDubFilter**)fa->filter_data;
    return f ? f->RunProc(fa, ff) : 1;
}

long baseParamProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff)
{
    CVirtualDubFilter* f = *(CVirtualDubFilter**)fa->filter_data;
    return f ? f->ParamProc(fa, ff) : 1;
}

int baseConfigProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff, VDXHWND hwnd)
{
    CVirtualDubFilter* f = *(CVirtualDubFilter**)fa->filter_data;
    return f ? f->ConfigProc(fa, ff, hwnd) : 1;
}

void baseStringProc(const VDXFilterActivation* fa, const VDXFilterFunctions* ff, char* str)
{
    CVirtualDubFilter* f = *(CVirtualDubFilter**)fa->filter_data;
    if(f) f->StringProc(fa, ff, str);
}

bool baseFssProc(VDXFilterActivation* fa, const VDXFilterFunctions* ff, char* buf, int buflen)
{
    CVirtualDubFilter* f = *(CVirtualDubFilter**)fa->filter_data;
    return f ? f->FssProc(fa, ff, buf, buflen) : false;
}

void vobsubScriptConfig(IVDXScriptInterpreter* isi, void* lpVoid, VDXScriptValue* argv, int argc)
{
    VDXFilterActivation* fa = (VDXFilterActivation*)lpVoid;
    CVirtualDubFilter* f = *(CVirtualDubFilter**)fa->filter_data;
    if(f) delete f;
    f = new CVobSubVirtualDubFilter(CString(*argv[0].asString()));
    *(CVirtualDubFilter**)fa->filter_data = f;
}

void textsubScriptConfig(IVDXScriptInterpreter* isi, void* lpVoid, VDXScriptValue* argv, int argc)
{
    VDXFilterActivation* fa = (VDXFilterActivation*)lpVoid;
    CVirtualDubFilter* f = *(CVirtualDubFilter**)fa->filter_data;
    if(f) delete f;
    f = new CTextSubVirtualDubFilter(CString(*argv[0].asString()), argv[1].asInt());
    *(CVirtualDubFilter**)fa->filter_data = f;
}

VDXScriptFunctionDef vobsub_func_defs[] =
{
    { (VDXScriptFunctionPtr)vobsubScriptConfig, "Config", "0s" },
    { NULL },
};

VDXScriptObject vobsub_obj =
{
    NULL, vobsub_func_defs
};

struct VDXFilterDefinition filterDef_vobsub =
{
    NULL, NULL, NULL,       // next, prev, module
    "VobSub",				// name
    "Adds subtitles from a vob sequence.", // desc
    "Gabest",               // maker
    NULL,                   // private_data
    sizeof(CVirtualDubFilter**), // inst_data_size
    vobsubInitProc,         // initProc
    baseDeinitProc,			// deinitProc
    baseRunProc,			// runProc
    baseParamProc,			// paramProc
    baseConfigProc,			// configProc
    baseStringProc,			// stringProc
    NULL,					// startProc
    NULL,					// endProc
    &vobsub_obj,			// script_obj
    baseFssProc,			// fssProc
};

VDXScriptFunctionDef textsub_func_defs[] =
{
    { (VDXScriptFunctionPtr)textsubScriptConfig, "Config", "0si" },
    { NULL },
};

VDXScriptObject textsub_obj =
{
    NULL, textsub_func_defs
};

struct VDXFilterDefinition filterDef_textsub =
{
    NULL, NULL, NULL,		// next, prev, module
#ifdef _VSMOD
    "TextSubMod",			// name
#else
    "TextSub",				// name
#endif
    "Adds subtitles from srt, sub, psb, smi, ssa, ass file formats.", // desc
#ifdef _VSMOD
    "Teplofizik",			// maker
#else
    "Gabest",				// maker
#endif
    NULL,					// private_data
    sizeof(CVirtualDubFilter**), // inst_data_size
    textsubInitProc,		// initProc
    baseDeinitProc,			// deinitProc
    baseRunProc,			// runProc
    baseParamProc,			// paramProc
    baseConfigProc,			// configProc
    baseStringProc,			// stringProc
    NULL,					// startProc
    NULL,					// endProc
    &textsub_obj,			// script_obj
    baseFssProc,			// fssProc
};

static VDXFilterDefinition* fd_vobsub;
static VDXFilterDefinition* fd_textsub;

extern "C" __declspec(dllexport) int __cdecl VirtualdubFilterModuleInit2(VDXFilterModule *fm, const VDXFilterFunctions *ff, int& vdfd_ver, int& vdfd_compat)
{
    if(!(fd_vobsub = ff->addFilter(fm, &filterDef_vobsub, sizeof(VDXFilterDefinition)))
       || !(fd_textsub = ff->addFilter(fm, &filterDef_textsub, sizeof(VDXFilterDefinition))))
        return 1;

    vdfd_ver = VIRTUALDUB_FILTERDEF_VERSION;
    vdfd_compat = VIRTUALDUB_FILTERDEF_COMPATIBLE;

    return 0;
}

extern "C" __declspec(dllexport) void __cdecl VirtualdubFilterModuleDeinit(VDXFilterModule *fm, const VDXFilterFunctions *ff)
{
    ff->removeFilter(fd_textsub);
    ff->removeFilter(fd_vobsub);
}
}

//
// Avisynth interface
//

/*
namespace AviSynth1
{
#include <avisynth\avisynth1.h>

class CAvisynthFilter : public GenericVideoFilter, virtual public CFilter
{
public:
    CAvisynthFilter(PClip c, IScriptEnvironment* env) : GenericVideoFilter(c) {}

    PVideoFrame __stdcall GetFrame(int n, IScriptEnvironment* env)
    {
        PVideoFrame frame = child->GetFrame(n, env);

        env->MakeWritable(&frame);

        SubPicDesc dst;
        dst.w = vi.width;
        dst.h = vi.height;
        dst.pitch = frame->GetPitch();
        dst.bits = (void**)frame->GetWritePtr();
        dst.bpp = vi.BitsPerPixel();
        dst.type =
            vi.IsRGB32() ? (env->GetVar("RGBA").AsBool() ? MSP_RGBA : MSP_RGB32) :
                vi.IsRGB24() ? MSP_RGB24 :
                vi.IsYUY2() ? MSP_YUY2 :
                -1;

        float fps = m_fps > 0 ? m_fps : (float)vi.fps_numerator / vi.fps_denominator;

        Render(dst, (REFERENCE_TIME)(10000000i64 * n / fps), fps);

        return(frame);
    }
};

class CVobSubAvisynthFilter : public CVobSubFilter, public CAvisynthFilter
{
public:
    CVobSubAvisynthFilter(PClip c, const char* fn, IScriptEnvironment* env)
        : CVobSubFilter(AnsiFileName(fn))
        , CAvisynthFilter(c, env)
    {
        if(!m_pSubPicProvider)
            env->ThrowError("VobSub: Can't open \"%s\"", fn);
    }
};

AVSValue __cdecl VobSubCreateS(AVSValue args, void* user_data, IScriptEnvironment* env)
{
    return(new CVobSubAvisynthFilter(args[0].AsClip(), args[1].AsString(), env));
}

class CTextSubAvisynthFilter : public CTextSubFilter, public CAvisynthFilter
{
public:
    CTextSubAvisynthFilter(PClip c, IScriptEnvironment* env, const char* fn, int CharSet = DEFAULT_CHARSET, float fps = -1)
        : CTextSubFilter(AnsiFileName(fn), CharSet, fps)
        , CAvisynthFilter(c, env)
    {
        if(!m_pSubPicProvider)
#ifdef _VSMOD
            env->ThrowError("TextSubMod: Can't open \"%s\"", fn);
#else
            env->ThrowError("TextSub: Can't open \"%s\"", fn);
#endif
    }
};

AVSValue __cdecl TextSubCreateS(AVSValue args, void* user_data, IScriptEnvironment* env)
{
    return(new CTextSubAvisynthFilter(args[0].AsClip(), env, args[1].AsString()));
}

AVSValue __cdecl TextSubCreateSI(AVSValue args, void* user_data, IScriptEnvironment* env)
{
    return(new CTextSubAvisynthFilter(args[0].AsClip(), env, args[1].AsString(), args[2].AsInt()));
}

AVSValue __cdecl TextSubCreateSIF(AVSValue args, void* user_data, IScriptEnvironment* env)
{
    return(new CTextSubAvisynthFilter(args[0].AsClip(), env, args[1].AsString(), args[2].AsInt(), args[3].AsFloat()));
}

AVSValue __cdecl MaskSubCreateSIIFI(AVSValue args, void* user_data, IScriptEnvironment* env)
{
    AVSValue rgb32("RGB32");
    AVSValue  tab[5] =
    {
        args[1],
        args[2],
        args[3],
        args[4],
        rgb32
    };
    AVSValue value(tab, 5);
    const char * nom[5] =
    {
        "width",
        "height",
        "fps",
        "length",
        "pixel_type"
    };
    AVSValue clip(env->Invoke("Blackness", value, nom));
    env->SetVar(env->SaveString("RGBA"), true);
    return(new CTextSubAvisynthFilter(clip.AsClip(), env, args[0].AsString()));
}

extern "C" __declspec(dllexport) const char* __stdcall AvisynthPluginInit(IScriptEnvironment* env)
{
    env->AddFunction("VobSub", "cs", VobSubCreateS, 0);
#ifdef _VSMOD
    env->AddFunction("TextSubMod", "cs", TextSubCreateS, 0);
    env->AddFunction("TextSubMod", "csi", TextSubCreateSI, 0);
    env->AddFunction("TextSubMod", "csif", TextSubCreateSIF, 0);
    env->AddFunction("MaskSubMod", "siifi", MaskSubCreateSIIFI, 0);
#else
    env->AddFunction("TextSub", "cs", TextSubCreateS, 0);
    env->AddFunction("TextSub", "csi", TextSubCreateSI, 0);
    env->AddFunction("TextSub", "csif", TextSubCreateSIF, 0);
    env->AddFunction("MaskSub", "siifi", MaskSubCreateSIIFI, 0);
#endif
    env->SetVar(env->SaveString("RGBA"), false);
    return(NULL);
}
}
*/

#include <emmintrin.h>

namespace AviSynthPlus
{
#include <avisynth/avisynth.h>

static bool s_fSwapUV = false;

class AVSFFrameBuf
{
protected:
    AVSFFrameBuf()
        : subpic{}
        , subpic2{}
    {
    }

public:
    virtual ~AVSFFrameBuf() {}
    virtual void WriteTo(PVideoFrame& frame) = 0;
    SubPicDesc subpic;
    SubPicDesc subpic2;

private:
    AVSFFrameBuf(const AVSFFrameBuf*) = delete;
    AVSFFrameBuf* operator = (const AVSFFrameBuf*) = delete;
};

template<int BITDEPTH>
class AVSFYUVBuf : public AVSFFrameBuf
{
    uint8_t* Buffer;

    uint8_t* BufDatas[3];
    uint8_t* BufDatas2[3];
    int BufStrides[3];

    template<int BC>
    static inline void SplitBits(int sampleCount, const uint16_t* src, uint8_t* dst1, uint8_t* dst2)
    {
        auto srcEnd = src + sampleCount;
        auto sse2End = src + sampleCount - 8;
        if (uintptr_t(src) & 0xf)
            sse2End = src;

        __m128i lomask = _mm_set1_epi16(0xffi16);
        while (src <= sse2End)
        {
            __m128i buf = _mm_load_si128((const __m128i*)src);
            __m128i hi, lo;

            if (BC == 16)
            {
                hi = _mm_srli_epi16(buf, 8);
                hi = _mm_packus_epi16(hi, hi);
                lo = _mm_and_si128(buf, lomask);
                lo = _mm_packus_epi16(lo, lo);
            }
            else if (BC == 10)
            {
                hi = _mm_srli_epi16(buf, 2);
                hi = _mm_packus_epi16(hi, hi);
                lo = _mm_slli_epi16(buf, 6);
                lo = _mm_and_si128(lo, lomask);
                lo = _mm_packus_epi16(lo, lo);
            }
            _mm_storel_epi64((__m128i*)dst1, hi);
            _mm_storel_epi64((__m128i*)dst2, lo);
            dst1 += 8;
            dst2 += 8;
            src += 8;
        }

        while (src < srcEnd)
        {
            if (BITDEPTH == 10)
            {
                *dst1 = ((*src) >> 2) & 0xff;
                *dst2 = ((*src) << 6) & 0xff;
            }
            else if (BITDEPTH == 16)
            {
                *dst1 = ((*src) >> 8) & 0xff;
                *dst2 = (*src) & 0xff;
            }

            dst1 += 1;
            dst2 += 1;
            src += 1;
        }
    }

    template<int BC>
    static inline void MergeBits(int sampleCount, uint16_t* dst, const uint8_t* src1, const uint8_t* src2)
    {
        auto srcEnd = dst + sampleCount;
        auto sse2End = dst + sampleCount - 8;
        if (uintptr_t(dst) & 0xf)
            sse2End = dst;

        while (dst < sse2End)
        {
            __m128i hbuf = _mm_loadl_epi64((const __m128i*) src1);
            __m128i lbuf = _mm_loadl_epi64((const __m128i*) src2);
            hbuf = _mm_unpacklo_epi8(hbuf, _mm_setzero_si128());
            hbuf = _mm_slli_epi16(hbuf, 8);
            lbuf = _mm_unpacklo_epi8(lbuf, _mm_setzero_si128());
            hbuf = _mm_adds_epi16(hbuf, lbuf);
            if (BC == 10)
                hbuf = _mm_srli_epi16(hbuf, 6);

            _mm_store_si128((__m128i*)dst, hbuf);
            src1 += 8;
            src2 += 8;
            dst += 8;
        }

        while (dst < srcEnd)
        {
            *dst = (*src1 << 8) | *src2;
            if (BC == 10)
                *dst >>= 6;
            src1 += 1;
            src2 += 1;
            dst += 1;
        }
    }

public:
    ~AVSFYUVBuf()
    {
        if (Buffer)
            free(Buffer);
    }

    AVSFYUVBuf(PVideoFrame& frame, const VideoInfo& vi)
    {
        int totalSize = 0;
        const int planes[3] = { PLANAR_Y, PLANAR_U, PLANAR_V };

        for (int i = 0; i < 3; ++i)
        {
            BufStrides[i] = frame->GetPitch(planes[i]);
            totalSize += BufStrides[i] * frame->GetHeight(planes[i]);
        }

        Buffer = (uint8_t*)malloc(totalSize);
        if (!Buffer)
            throw ::std::bad_alloc();

        if (BITDEPTH <= 8)
        {
            uint8_t* currPtr = Buffer;
            for (int i = 0; i < 3; ++i)
            {
                BufDatas[i] = currPtr;
                currPtr += static_cast<size_t>(BufStrides[i]) * frame->GetHeight(planes[i]);

                const uint8_t* p = frame->GetReadPtr(planes[i]);
                memcpy(BufDatas[i], p, static_cast<size_t>(frame->GetPitch(planes[i]) * frame->GetHeight(planes[i])));
            }
        }
        else
        {
            for (int i = 0; i < 3; ++i)
                BufStrides[i] /= 2;

            uint8_t* currPtr = Buffer;

            for (int i = 0; i < 3; ++i)
            {
                BufDatas[i] = currPtr;
                currPtr += static_cast<size_t>(BufStrides[i] * frame->GetHeight(planes[i]));
            }

            for (int i = 0; i < 3; ++i)
            {
                BufDatas2[i] = currPtr;
                currPtr += static_cast<size_t>(BufStrides[i] * frame->GetHeight(planes[i]));
            }

            for (int i = 0; i < 3; ++i)
            {
                const uint8_t* p = frame->GetReadPtr(planes[i]);
                int srcStride = frame->GetPitch(planes[i]);
                int wEnd = frame->GetRowSize(planes[i]) / 2;
                int hEnd = frame->GetHeight(planes[i]);

                for (int h = 0; h < hEnd; ++h)
                {
                    const uint16_t* pSample = reinterpret_cast<const uint16_t*>(p + h * srcStride);
                    uint8_t* pDstSample = BufDatas[i] + h * BufStrides[i];
                    uint8_t* pDstSample2 = BufDatas2[i] + h * BufStrides[i];
                    SplitBits<BITDEPTH>(wEnd, pSample, pDstSample, pDstSample2);
                }
            }
        }

        subpic.w = vi.width;
        subpic.h = vi.height;
        subpic.pitch = BufStrides[0];
        subpic.pitchUV = BufStrides[1];
        subpic.bits = BufDatas[0];
        subpic.bitsU = BufDatas[1];
        subpic.bitsV = BufDatas[2];
        subpic.bpp = 8;

        if (BITDEPTH > 8)
        {
            subpic2.w = vi.width;
            subpic2.h = vi.height;
            subpic2.pitch = BufStrides[0];
            subpic2.pitchUV = BufStrides[1];
            subpic2.bits = BufDatas2[0];
            subpic2.bitsU = BufDatas2[1];
            subpic2.bitsV = BufDatas2[2];
            subpic2.bpp = 8;
        }

        // planar YUV of 4:2:0, 4:2:2 and 4:4:4 (the two last from Asd-g, 32b0d59e); a clip of grey has no chroma to
        // draw on, and other layouts are left as they are
        subpic.type = vi.Is444() ? MSP_YV24 : vi.Is422() ? MSP_YV16 : !vi.Is420() ? -1 :
            (BITDEPTH <= 8 && vi.pixel_type == VideoInfo::CS_IYUV) != s_fSwapUV ? MSP_IYUV : MSP_YV12;

        if (BITDEPTH > 8)
            subpic2.type = subpic.type;
    }

    void WriteTo(PVideoFrame& frame) override
    {
        const int planes[3] = { PLANAR_Y, PLANAR_U, PLANAR_V };

        if (BITDEPTH <= 8)
        {
            for (int i = 0; i < 3; ++i)
            {
                int dstStride = frame->GetPitch(planes[i]);
                uint8_t* pDst = frame->GetWritePtr(planes[i]);
                int srcStride = BufStrides[i];
                const uint8_t* pSrc = BufDatas[i];
                int wEnd = frame->GetRowSize(planes[i]);
                int hEnd = frame->GetHeight(planes[i]);
                for (int h = 0; h < hEnd; ++h)
                {
                    uint8_t* pDstRow = pDst + h * dstStride;
                    const uint8_t* pSrcRow = pSrc + h * srcStride;
                    memcpy(pDstRow, pSrcRow, wEnd);
                }
            }
        }
        else
        {
            for (int i = 0; i < 3; ++i)
            {
                int dstStride = frame->GetPitch(planes[i]);
                uint8_t* pDst = frame->GetWritePtr(planes[i]);
                int srcStride = BufStrides[i];
                const uint8_t* pSrc = BufDatas[i];
                const uint8_t* pSrc2 = BufDatas2[i];
                int wEnd = frame->GetRowSize(planes[i]) / 2;
                int hEnd = frame->GetHeight(planes[i]);
                for (int h = 0; h < hEnd; ++h)
                {
                    uint16_t* pDstSample = reinterpret_cast<uint16_t*>(pDst + h * dstStride);
                    const uint8_t* pSrcSample = pSrc + h * srcStride;
                    const uint8_t* pSrcSample2 = pSrc2 + h * srcStride;

                    MergeBits<BITDEPTH>(wEnd, pDstSample, pSrcSample, pSrcSample2);
                }
            }
        }
    }
};


class CAvisynthFilter : public GenericVideoFilter, virtual public CFilter
{
    bool accurate;
    bool blend_video;
    bool rgba; // the script's RGBA when the filter was made: MT worker threads do not see the script's variables
    bool v8;   // AviSynth+ with frame properties

public:
    VFRTranslator *vfr;

    CAvisynthFilter(PClip c, IScriptEnvironment* env, VFRTranslator *_vfr = 0, bool _accurate = false, bool _blend_video = false)
        : GenericVideoFilter(c), accurate(_accurate), blend_video(_blend_video), vfr(_vfr), v8(env->FunctionExists("propShow"))
    {
        if (blend_video && !vi.IsRGB32())
            env->ThrowError("TextSubMod: blend_video needs an RGB32 clip");
        rgba = false;
        try
        {
            rgba = env->GetVar("RGBA").AsBool();
        }
        catch (const IScriptEnvironment::NotFound&)
        {
        }
    }

    int __stdcall SetCacheHints(int cachehints, int frame_range) override
    {
        return cachehints == CACHE_GET_MTMODE ? MT_SERIALIZED : 0;
    }

    PVideoFrame __stdcall GetFrame(int n, IScriptEnvironment* env)
    {
        for (Whole whole;;)
        {
            try
            {
                const PVideoFrame frame = DrawFrame(n, env);
                if (whole.Is()) return frame;
            }
            catch (const ::std::bad_alloc&) {}
            Forget();
            if (!whole.Again())
#ifdef _VSMOD
                env->ThrowError("TextSubMod: not enough memory to draw the subtitles of frame %d", n);
#else
                env->ThrowError("TextSub: not enough memory to draw the subtitles of frame %d", n);
#endif
        }
    }

private:
    PVideoFrame DrawFrame(int n, IScriptEnvironment* env)
    {
        PVideoFrame frame = child->GetFrame(n, env);

        if (WantsVideoMatrix())
        {
            int matrix = -1, range = -1;

            if (v8)
            {
                const AVSMap* props = env->getFramePropsRO(frame);
                int error = 0;
                const int64_t m = env->propGetInt(props, "_Matrix", 0, &error);
                if (!error) matrix = static_cast<int>(m);
                const int64_t r = env->propGetInt(props, "_ColorRange", 0, &error);
                if (!error) range = static_cast<int>(r);
            }

            SetVideoMatrix(matrix, range, vi.width, vi.height);
        }

        env->MakeWritable(&frame);

        if (vi.IsRGB() || vi.IsYUY2())
        {
            SubPicDesc dst;
            dst.w = vi.width;
            dst.h = vi.height;
            dst.pitch = frame->GetPitch();
            dst.bits = (void**)frame->GetWritePtr();
            dst.bpp = vi.BitsPerPixel();
            dst.type =
                vi.IsRGB32() ? (rgba ? MSP_RGBA : MSP_RGB32) :
                vi.IsRGB24() ? MSP_RGB24 :
                vi.IsYUY2() ? MSP_YUY2 :
                -1;

            float fps = m_fps > 0 ? m_fps : (float)vi.fps_numerator / vi.fps_denominator;

            REFERENCE_TIME timestamp;

            if (!vfr)
                timestamp = (REFERENCE_TIME)(10000000i64 * n / fps);
            else
                timestamp = (REFERENCE_TIME)(10000000 * vfr->TimeStampFromFrameNumber(n));

            if (blend_video && dst.type == MSP_RGB32)
                RenderDirect(dst, timestamp, fps);
            else
                Render(dst, timestamp, fps);
        }
        else
        {
            ::std::unique_ptr<AVSFFrameBuf> frameBuf;

            switch (vi.BitsPerComponent())
            {
                case 8: frameBuf = ::std::make_unique<AVSFYUVBuf<8>>(frame, vi); break;
                case 10: frameBuf = ::std::make_unique<AVSFYUVBuf<10>>(frame, vi); break;
                case 16: frameBuf = ::std::make_unique<AVSFYUVBuf<16>>(frame, vi); break;
                default: env->ThrowError("This is not supported format."); break;
            }            

            float fps = m_fps > 0 ? m_fps : (float)vi.fps_numerator / vi.fps_denominator;

            REFERENCE_TIME timestamp;

            if (!vfr)
                timestamp = (REFERENCE_TIME)(10000000i64 * n / fps);
            else
                timestamp = (REFERENCE_TIME)(10000000 * vfr->TimeStampFromFrameNumber(n));

            Render(frameBuf->subpic, timestamp, fps);

            if (accurate && frameBuf->subpic2.bits)
               Render(frameBuf->subpic2, timestamp, fps);

            frameBuf->WriteTo(frame);
        }       

        return(frame);
    }
};

class CVobSubAvisynthFilter : public CVobSubFilter, public CAvisynthFilter
{
public:
    CVobSubAvisynthFilter(PClip c, const char* fn, IScriptEnvironment* env, bool utf8, bool accurate, long refused = vsfm::Refused())
        : CVobSubFilter(utf8 ? CString(Utf8ToWideChar(fn).get()) : AnsiFileName(fn))
        , CAvisynthFilter(c, env, nullptr, accurate)
    {
        if(vsfm::Refused() != refused)
            env->ThrowError("VobSub: not enough memory to open \"%s\"", fn);
        if(!m_pSubPicProvider)
            env->ThrowError("VobSub: Can't open \"%s\"", fn);
    }
};

AVSValue __cdecl VobSubCreateS(AVSValue args, void* user_data, IScriptEnvironment* env)
{
    bool utf8 = false;
    if (args[2].Defined())
        utf8 = args[2].AsBool(false);
    return(new CVobSubAvisynthFilter(args[0].AsClip(), args[1].AsString(), env, utf8, args[3].AsBool(false)));
}

class CTextSubAvisynthFilter : public CTextSubFilter, public CAvisynthFilter
{
public:
    CTextSubAvisynthFilter(PClip c, IScriptEnvironment* env, const char* fn, int CharSet = DEFAULT_CHARSET, float fps = -1, VFRTranslator *vfr = 0, bool utf8 = false, bool accurate = false, bool blend_video = false, float hdr = 0, bool libass = false,
                            long refused = vsfm::Refused()) //vfr patch
        : CTextSubFilter(utf8 ? CString(Utf8ToWideChar(fn).get()) : AnsiFileName(fn), CharSet, fps, libass)
        , CAvisynthFilter(c, env, vfr, accurate, blend_video)
    {
        if(vsfm::Refused() != refused) // some of its lines may be missing
#ifdef _VSMOD
            env->ThrowError("TextSubMod: not enough memory to open \"%s\"", fn);
#else
            env->ThrowError("TextSub: not enough memory to open \"%s\"", fn);
#endif
        if(!m_pSubPicProvider)
#ifdef _VSMOD
            env->ThrowError("TextSubMod: Can't open \"%s\"", fn);
#else
            env->ThrowError("TextSub: Can't open \"%s\"", fn);
#endif
        if(const char* wrong = SetHdrPass(hdr))
            env->ThrowError("TextSubMod: %s", wrong);
    }
};

AVSValue __cdecl TextSubCreateGeneral(AVSValue args, void* user_data, IScriptEnvironment* env)
{
    if(!args[1].Defined())
#ifdef _VSMOD
        env->ThrowError("TextSubMod: You must specify a subtitle file to use");
#else
        env->ThrowError("TextSub: You must specify a subtitle file to use");
#endif
    VFRTranslator *vfr = 0;
    if(args[4].Defined())
        vfr = GetVFRTranslator(args[4].AsString());

    bool utf8 = false;
    if (args[5].Defined())
        utf8 = args[5].AsBool(false);

    // who draws the script: this filter, or libass (plain ASS and other formats; it knows none of this filter's tags)
    const CStringA renderer(args[9].AsString("vsfiltermod"));
    const bool libass = !renderer.CompareNoCase("libass");
    if(!libass && renderer.CompareNoCase("vsfiltermod"))
        env->ThrowError("TextSubMod: renderer must be \"vsfiltermod\" or \"libass\"");

    return(new CTextSubAvisynthFilter(
               args[0].AsClip(),
               env,
               args[1].AsString(),
               args[2].AsInt(DEFAULT_CHARSET),
               args[3].AsFloat(-1),
               vfr,
               utf8,
               args[6].AsBool(false),
               args[7].AsBool(false),
               (float)args[8].AsFloat(0),
               libass));
}

AVSValue __cdecl TextSubSwapUV(AVSValue args, void* user_data, IScriptEnvironment* env)
{
    s_fSwapUV = args[0].AsBool(false);
    return(AVSValue());
}

AVSValue __cdecl MaskSubCreate(AVSValue args, void* user_data, IScriptEnvironment* env)/*SIIFI*/
{
    if(!args[0].Defined())
#ifdef _VSMOD
        env->ThrowError("MaskSubMod: You must specify a subtitle file to use");
#else
        env->ThrowError("MaskSub: You must specify a subtitle file to use");
#endif
    if(!args[3].Defined() && !args[6].Defined())
#ifdef _VSMOD
        env->ThrowError("MaskSubMod: You must specify either FPS or a VFR timecodes file");
#else
        env->ThrowError("MaskSub: You must specify either FPS or a VFR timecodes file");
#endif
    VFRTranslator *vfr = 0;
    if(args[6].Defined())
        vfr = GetVFRTranslator(args[6].AsString());

    bool utf8 = false;
    if (args[7].Defined())
        utf8 = args[7].AsBool(false);

    AVSValue rgb32("RGB32");
    AVSValue fps(args[3].AsFloat(25));
    AVSValue  tab[6] =
    {
        args[1],
        args[2],
        args[3],
        args[4],
        rgb32
    };
    AVSValue value(tab, 5);
    const char * nom[5] =
    {
        "width",
        "height",
        "fps",
        "length",
        "pixel_type"
    };
    AVSValue clip(env->Invoke("Blackness", value, nom));
    env->SetVar(env->SaveString("RGBA"), true);
    //return(new CTextSubAvisynthFilter(clip.AsClip(), env, args[0].AsString()));
    return(new CTextSubAvisynthFilter(
               clip.AsClip(),
               env,
               args[0].AsString(),
               args[5].AsInt(DEFAULT_CHARSET),
               args[3].AsFloat(-1),
               vfr,
               utf8,
               args[8].AsBool(false)));
}

const AVS_Linkage* AVS_linkage;

extern "C" __declspec(dllexport)
const char* __stdcall AvisynthPluginInit3(IScriptEnvironment * env, const AVS_Linkage* const vectors)
{
    AVS_linkage = vectors;

    env->AddFunction("VobSub", "cs[utf8]b[accurate]b", VobSubCreateS, 0);
#ifdef _VSMOD
    env->AddFunction("TextSubMod", "c[file]s[charset]i[fps]f[vfr]s[utf8]b[accurate]b[blend_video]b[hdr]f[renderer]s", TextSubCreateGeneral, 0);
    env->AddFunction("TextSubModSwapUV", "b", TextSubSwapUV, 0);
    env->AddFunction("MaskSubMod", "[file]s[width]i[height]i[fps]f[length]i[charset]i[vfr]s[utf8]b[accurate]b", MaskSubCreate, 0);
#else
    env->AddFunction("TextSub", "c[file]s[charset]i[fps]f[vfr]s", TextSubCreateGeneral, 0);
    env->AddFunction("TextSubSwapUV", "b", TextSubSwapUV, 0);
    env->AddFunction("MaskSub", "[file]s[width]i[height]i[fps]f[length]i[charset]i[vfr]s", MaskSubCreate, 0);
#endif
    env->SetVar(env->SaveString("RGBA"), false);
    return(NULL);
}
}

//
// VapourSynth interface
//

namespace VapourSynth {
#include <VapourSynth.h>
#include <VSHelper.h>

    class CTextSubVapourSynthFilter : public CTextSubFilter {
    public:
        CTextSubVapourSynthFilter(const wchar_t * file, const int charset, const float fps, const bool libass, int * error) : CTextSubFilter(CString(file), charset, fps, libass) {
            *error = !m_pSubPicProvider ? 1 : 0;
        }
    };

    class CVobSubVapourSynthFilter : public CVobSubFilter {
    public:
        CVobSubVapourSynthFilter(const wchar_t * file, int * error) : CVobSubFilter(CString(file)) {
            *error = !m_pSubPicProvider ? 1 : 0;
        }
    };

    struct VSFilterData {
        VSNodeRef* node;
        const VSVideoInfo * vi;
        float fps;
        VFRTranslator * vfr;
        CTextSubVapourSynthFilter * textsub;
        CVobSubVapourSynthFilter * vobsub;
        bool accurate16bit;
        bool blendVideo;
    };

    static void VS_CC vsfilterInit(VSMap *in, VSMap *out, void **instanceData, VSNode *node, VSCore *core, const VSAPI *vsapi) {
        VSFilterData * d = static_cast<VSFilterData *>(*instanceData);
        vsapi->setVideoInfo(d->vi, 1, node);
    }

	class VSFFrameBuf
	{
	protected:
		VSFFrameBuf()
            : subpic{}
            , subpic2{}
        {
        }

	public:
		virtual ~VSFFrameBuf() {}
		virtual void WriteTo(VSFrameRef* frame) = 0;
		SubPicDesc subpic;
        SubPicDesc subpic2;

	private:
		VSFFrameBuf(const VSFFrameBuf*) = delete;
		VSFFrameBuf* operator = (const VSFFrameBuf*) = delete;
	};

	template<int BITDEPTH>
	class VSFYUVBuf : public VSFFrameBuf
	{
		uint8_t* Buffer;

		uint8_t* BufDatas[3];
		uint8_t* BufDatas2[3]; 
		int BufStrides[3];
		int ssW, ssH; // how many times the chroma planes are halved across and down

		const VSAPI* api;
		const VSFilterData* d;

		template<int BC>
		static inline void SplitBits(int sampleCount, const uint16_t* src, uint8_t* dst1, uint8_t* dst2)
		{
			auto srcEnd = src + sampleCount;
			auto sse2End = src + sampleCount - 8;
			if (uintptr_t(src) & 0xf)
				sse2End = src;

			__m128i lomask = _mm_set1_epi16(0xffi16);
			while (src <= sse2End)
			{
				__m128i buf = _mm_load_si128((const __m128i*)src);
				__m128i hi, lo;

				if (BC == 16)
				{
					hi = _mm_srli_epi16(buf, 8);
					hi = _mm_packus_epi16(hi, hi);
					lo = _mm_and_si128(buf, lomask);
					lo = _mm_packus_epi16(lo, lo);
				}
				else if (BC == 10)
				{
					hi = _mm_srli_epi16(buf, 2);
					hi = _mm_packus_epi16(hi, hi);
					lo = _mm_slli_epi16(buf, 6);
					lo = _mm_and_si128(lo, lomask);
					lo = _mm_packus_epi16(lo, lo);
				}
				_mm_storel_epi64((__m128i*)dst1, hi);
				_mm_storel_epi64((__m128i*)dst2, lo);
				dst1 += 8;
				dst2 += 8;
				src += 8;
			}

			while (src < srcEnd)
			{
				if (BITDEPTH == 10)
				{
					*dst1 = ((*src) >> 2) & 0xff;
					*dst2 = ((*src) << 6) & 0xff;
				}
				else if (BITDEPTH == 16)
				{
					*dst1 = ((*src) >> 8) & 0xff;
					*dst2 = (*src) & 0xff;
				}

				dst1 += 1;
				dst2 += 1;
				src += 1;
			}
		}

		template<int BC>
		static inline void MergeBits(int sampleCount, uint16_t* dst, const uint8_t* src1, const uint8_t* src2)
		{
			auto srcEnd = dst + sampleCount;
			auto sse2End = dst + sampleCount - 8;
			if (uintptr_t(dst) & 0xf)
				sse2End = dst;

			while (dst < sse2End)
			{
				__m128i hbuf = _mm_loadl_epi64((const __m128i*) src1);
				__m128i lbuf = _mm_loadl_epi64((const __m128i*) src2);
				hbuf = _mm_unpacklo_epi8(hbuf, _mm_setzero_si128());
				hbuf = _mm_slli_epi16(hbuf, 8);
				lbuf = _mm_unpacklo_epi8(lbuf, _mm_setzero_si128());
				hbuf = _mm_adds_epi16(hbuf, lbuf);
				if (BC == 10)
					hbuf = _mm_srli_epi16(hbuf, 6);

				_mm_store_si128((__m128i*)dst, hbuf);
				src1 += 8;
				src2 += 8;
				dst += 8;
			}

			while (dst < srcEnd)
			{
				*dst = (*src1 << 8) | *src2;
				if (BC == 10)
					*dst >>= 6;
				src1 += 1;
				src2 += 1;
				dst += 1;
			}
		}

	public:
		~VSFYUVBuf()
		{
			if (Buffer)
				free(Buffer);
		}

		VSFYUVBuf(const VSAPI* api, VSCore *core, const VSFilterData* d, const VSFrameRef* frame)
			: api(api), d(d)
		{
			// the chroma planes are as large as the format says: 4:2:0, 4:2:2 or 4:4:4
			ssW = d->vi->format->subSamplingW;
			ssH = d->vi->format->subSamplingH;
			const int hUV = d->vi->height >> ssH;

			int totalSize = 0;
			for (int i = 0; i < 3; ++i)
			{
				BufStrides[i] = api->getStride(frame, i);
				totalSize += BufStrides[i] * (i == 0 ? d->vi->height : hUV);
			}
			Buffer = (uint8_t*)malloc(totalSize);
			if (!Buffer)
				throw ::std::bad_alloc();

			if (BITDEPTH <= 8)
			{
				BufDatas[0] = Buffer;
				BufDatas[1] = BufDatas[0] + BufStrides[0] * d->vi->height;
				BufDatas[2] = BufDatas[1] + BufStrides[1] * hUV;

				for (int i = 0; i < 3; ++i)
				{
					const uint8_t* p = api->getReadPtr(frame, i);
					memcpy(BufDatas[i], p, api->getStride(frame, i) * (i == 0 ? d->vi->height : hUV));
				}
			}
			else
			{
				for (int i = 0; i < 3; ++i)
					BufStrides[i] /= 2;

				BufDatas[0] = Buffer;
				BufDatas[1] = BufDatas[0] + BufStrides[0] * d->vi->height;
				BufDatas[2] = BufDatas[1] + BufStrides[1] * hUV;
				BufDatas2[0] = BufDatas[2] + BufStrides[2] * hUV;
				BufDatas2[1] = BufDatas2[0] + BufStrides[0] * d->vi->height;
				BufDatas2[2] = BufDatas2[1] + BufStrides[1] * hUV;

				for (int i = 0; i < 3; ++i)
				{
					const uint8_t* p = api->getReadPtr(frame, i);
					int srcStride = api->getStride(frame, i);

					int wEnd = i == 0 ? d->vi->width : d->vi->width >> ssW;
					int hEnd = i == 0 ? d->vi->height : d->vi->height >> ssH;
					uint8_t* pDst = BufDatas[i];
					uint8_t* pDst2 = BufDatas2[i];

					for (int h = 0; h < hEnd; ++h)
					{
						const uint16_t* pSample = reinterpret_cast<const uint16_t*>(p + h * srcStride);
						uint8_t* pDstSample = BufDatas[i] + h * BufStrides[i];
						uint8_t* pDstSample2 = BufDatas2[i] + h * BufStrides[i];
						SplitBits<BITDEPTH>(wEnd, pSample, pDstSample, pDstSample2);
					}
				}
			}

			subpic.w = d->vi->width;
			subpic.h = d->vi->height;
			subpic.pitch = BufStrides[0];
			subpic.pitchUV = BufStrides[1];
			subpic.bits = BufDatas[0];
			subpic.bitsU = BufDatas[1];
			subpic.bitsV = BufDatas[2];
			subpic.bpp = 8;

            // (4:2:2 and 4:4:4 from Asd-g, 32b0d59e; the filter takes no other layout)
            const int mspType = ssW == 0 && ssH == 0 ? MSP_YV24 : ssW == 1 && ssH == 0 ? MSP_YV16 : MSP_YV12;

            subpic.type = mspType;

            if (BITDEPTH > 8)
            {
                subpic2.w = d->vi->width;
                subpic2.h = d->vi->height;
                subpic2.pitch = BufStrides[0];
                subpic2.pitchUV = BufStrides[1];
                subpic2.bits = BufDatas2[0];
                subpic2.bitsU = BufDatas2[1];
                subpic2.bitsV = BufDatas2[2];
                subpic2.bpp = 8;
                subpic2.type = mspType;
            }
		}

		void WriteTo(VSFrameRef* frame) override
		{
			if (BITDEPTH <= 8)
			{
				for (int i = 0; i < 3; ++i)
				{
					int dstStride = api->getStride(frame, i);
					uint8_t* pDst = api->getWritePtr(frame, i);
					int srcStride = BufStrides[i];
					const uint8_t* pSrc = BufDatas[i];
					int wEnd = i == 0 ? d->vi->width : d->vi->width >> ssW;
					int hEnd = i == 0 ? d->vi->height : d->vi->height >> ssH;
					for (int h = 0; h < hEnd; ++h)
					{
						uint8_t* pDstRow = pDst + h * dstStride;
						const uint8_t* pSrcRow = pSrc + h * srcStride;
						memcpy(pDstRow, pSrcRow, wEnd);
					}
				}
			}
			else
			{
				for (int i = 0; i < 3; ++i)
				{
					int dstStride = api->getStride(frame, i);
					uint8_t* pDst = api->getWritePtr(frame, i);
					int srcStride = BufStrides[i];
					const uint8_t* pSrc = BufDatas[i];
					const uint8_t* pSrc2 = BufDatas2[i];
					int wEnd = i == 0 ? d->vi->width : d->vi->width >> ssW;
					int hEnd = i == 0 ? d->vi->height : d->vi->height >> ssH;
					for (int h = 0; h < hEnd; ++h)
					{
						uint16_t* pDstSample = reinterpret_cast<uint16_t*>(pDst + h * dstStride);
						const uint8_t* pSrcSample = pSrc + h * srcStride;
						const uint8_t* pSrcSample2 = pSrc2 + h * srcStride;

						MergeBits<BITDEPTH>(wEnd, pDstSample, pSrcSample, pSrcSample2);
					}
				}
			}
		}
	};

	class VSFRGBBuf : public VSFFrameBuf
	{
        std::unique_ptr<uint8_t[]> buffer;
		const VSAPI* api;
		const VSFilterData* d;

	public:
		~VSFRGBBuf()
		{
		}

		VSFRGBBuf(const VSAPI* api, VSCore *core, const VSFilterData* d, const VSFrameRef* frame)
			: api(api), d(d)
		{
            // a plain buffer, not a compat BGR32 frame, which crashed on RGB24 clips (from Masaiki's fork of VSFilterMod,
            // 5d4125f1)
            buffer = std::make_unique<uint8_t[]>(d->vi->width * d->vi->height * 4);

			const int srcStride = api->getStride(frame, 0);
			const int tmpStride = d->vi->width*4;
			const uint8_t * srcpR = api->getReadPtr(frame, 0);
			const uint8_t * srcpG = api->getReadPtr(frame, 1);
			const uint8_t * srcpB = api->getReadPtr(frame, 2);
			uint8_t * VS_RESTRICT tmpp = buffer.get();

			tmpp += tmpStride * (d->vi->height - 1);

			for (int y = 0; y < d->vi->height; y++) {
				for (int x = 0; x < d->vi->width; x++) {
					tmpp[x * 4] = srcpB[x];
					tmpp[x * 4 + 1] = srcpG[x];
					tmpp[x * 4 + 2] = srcpR[x];
					tmpp[x * 4 + 3] = 0ui8;
				}

				srcpR += srcStride;
				srcpG += srcStride;
				srcpB += srcStride;
				tmpp -= tmpStride;
			}

			subpic.w = d->vi->width;
			subpic.h = d->vi->height;
			subpic.pitch = tmpStride;
			subpic.bits = buffer.get();
			subpic.bpp = 32;
			subpic.type = MSP_RGB32;
		}

		void WriteTo(VSFrameRef* frame) override
		{
			const int tmpStride = d->vi->width * 4;
			const int dstStride = api->getStride(frame, 0);
			const uint8_t * tmpp = buffer.get();
			uint8_t * VS_RESTRICT dstpR = api->getWritePtr(frame, 0);
			uint8_t * VS_RESTRICT dstpG = api->getWritePtr(frame, 1);
			uint8_t * VS_RESTRICT dstpB = api->getWritePtr(frame, 2);

			tmpp += tmpStride * (d->vi->height - 1);

			for (int y = 0; y < d->vi->height; y++) {
				for (int x = 0; x < d->vi->width; x++) {
					dstpB[x] = tmpp[x * 4];
					dstpG[x] = tmpp[x * 4 + 1];
					dstpR[x] = tmpp[x * 4 + 2];
				}

				tmpp -= tmpStride;
				dstpR += dstStride;
				dstpG += dstStride;
				dstpB += dstStride;
			}
		}
	};

    // a copy of the frame with the subtitles on it
    static VSFrameRef * vsfilterDraw(int n, const VSFilterData * d, const VSFrameRef * src, VSCore *core, const VSAPI *vsapi);

    static const VSFrameRef *VS_CC vsfilterGetFrame(int n, int activationReason, void **instanceData, void **frameData, VSFrameContext *frameCtx, VSCore *core, const VSAPI *vsapi) {
        const VSFilterData * d = static_cast<const VSFilterData *>(*instanceData);

        if (activationReason == arInitial) {
            vsapi->requestFrameFilter(n, d->node, frameCtx);
        } else if (activationReason == arAllFramesReady) {
            const VSFrameRef * src = vsapi->getFrameFilter(n, d->node, frameCtx);

            if (d->textsub && d->textsub->WantsVideoMatrix())
            {
                const VSMap* props = vsapi->getFramePropsRO(src);
                int err = 0;
                const int64_t m = vsapi->propGetInt(props, "_Matrix", 0, &err);
                const int matrix = err ? -1 : static_cast<int>(m);
                const int64_t r = vsapi->propGetInt(props, "_ColorRange", 0, &err);
                const int range = err ? -1 : static_cast<int>(r);
                d->textsub->SetVideoMatrix(matrix, range, d->vi->width, d->vi->height);
            }

            VSFrameRef * dst = nullptr;
            for (Whole whole;;)
            {
                dst = vsfilterDraw(n, d, src, core, vsapi);
                if (dst && whole.Is()) break;
                if (dst) vsapi->freeFrame(dst);
                dst = nullptr;
                if (d->textsub) d->textsub->Forget();
                else d->vobsub->Forget();
                if (whole.Again()) continue;
                vsapi->setFilterError(((d->textsub ? "TextSubMod" : "VobSub") + std::string(": not enough memory to draw the subtitles of frame ")
                                       + std::to_string((long long)n)).c_str(), frameCtx);
                break;
            }

            vsapi->freeFrame(src);
            return dst;
        }

        return nullptr;
    }

    static VSFrameRef * vsfilterDraw(int n, const VSFilterData * d, const VSFrameRef * src, VSCore *core, const VSAPI *vsapi) {
        VSFrameRef * dst = vsapi->copyFrame(src, core);
        try
        {
			std::unique_ptr<VSFFrameBuf> frameBuf;

			if (d->vi->format->colorFamily == cmRGB)
			{
				frameBuf.reset(new VSFRGBBuf(vsapi, core, d, src));
			}
			else if (d->vi->format->colorFamily == cmYUV)
			{
				if (d->vi->format->bitsPerSample == 8)
					frameBuf.reset(new VSFYUVBuf<8>(vsapi, core, d, src));
				else if (d->vi->format->bitsPerSample == 10)
					frameBuf.reset(new VSFYUVBuf<10>(vsapi, core, d, src));
				else if (d->vi->format->bitsPerSample == 16)
					frameBuf.reset(new VSFYUVBuf<16>(vsapi, core, d, src));
			}

			if (frameBuf)
			{
				REFERENCE_TIME timestamp;
				if (!d->vfr)
					timestamp = static_cast<REFERENCE_TIME>(10000000i64 * n / d->fps);
				else
					timestamp = static_cast<REFERENCE_TIME>(10000000 * d->vfr->TimeStampFromFrameNumber(n));

                if (d->textsub && d->blendVideo)
                {
                    d->textsub->RenderDirect(frameBuf->subpic, timestamp, d->fps);
                }
                else if (d->textsub)
                {
                    d->textsub->Render(frameBuf->subpic, timestamp, d->fps);
                    if (d->accurate16bit && frameBuf->subpic2.bits)
                        d->textsub->Render(frameBuf->subpic2, timestamp, d->fps);
                }
                else
                {
                    d->vobsub->Render(frameBuf->subpic, timestamp, d->fps);
                    if (d->accurate16bit && frameBuf->subpic2.bits)
                        d->vobsub->Render(frameBuf->subpic2, timestamp, d->fps);
                }

				frameBuf->WriteTo(dst);
			}
        }
        catch (const ::std::bad_alloc&)
        {
            vsapi->freeFrame(dst);
            return nullptr;
        }
        return dst;
    }

    static void VS_CC vsfilterFree(void *instanceData, VSCore *core, const VSAPI *vsapi) {
        VSFilterData * d = static_cast<VSFilterData *>(instanceData);

        vsapi->freeNode(d->node);

        delete d->textsub;
        delete d->vobsub;
        if (d->vfr) delete d->vfr;

        delete d;
    }

    static void VS_CC vsfilterCreate(const VSMap *in, VSMap *out, void *userData, VSCore *core, const VSAPI *vsapi) {
        std::unique_ptr<VSFilterData> ud(new VSFilterData{});
        VSFilterData& d = *ud;
        int err;

		const ::std::string filterName{ static_cast<const char *>(userData) };

        d.node = vsapi->propGetNode(in, "clip", 0, nullptr);
        d.vi = vsapi->getVideoInfo(d.node);

        static const int taken[] = { pfRGB24, pfYUV420P8, pfYUV420P10, pfYUV420P16, pfYUV422P8, pfYUV422P10, pfYUV422P16,
                                     pfYUV444P8, pfYUV444P10, pfYUV444P16 };
        bool known = false;
        for (int id : taken) known = known || d.vi->format->id == id;
        if (!isConstantFormat(d.vi) || !known) {
            vsapi->setError(out, (filterName + ": only constant format RGB24 and YUV 4:2:0, 4:2:2 and 4:4:4 of 8, 10 and 16 bits input supported").c_str());
            vsapi->freeNode(d.node);
            return;
        }

        std::string strfile;
        const char * _file = vsapi->propGetData(in, "file", 0, nullptr);
        if (!_file) _file = "";
        
        std::unique_ptr<wchar_t[]> file = Utf8ToWideChar(_file);

        int charset = int64ToIntS(vsapi->propGetInt(in, "charset", 0, &err));
        if (err)
            charset = DEFAULT_CHARSET;

        float fps = static_cast<float>(vsapi->propGetFloat(in, "fps", 0, &err));
        if (err)
            fps = -1.f;
        d.fps = (fps > 0.f || !d.vi->fpsNum) ? fps : static_cast<float>(d.vi->fpsNum) / d.vi->fpsDen;

        const char * vfr = vsapi->propGetData(in, "vfr", 0, &err);
        if (!err)
            d.vfr = GetVFRTranslator(vfr);

        if (!d.vi->fpsNum && fps <= 0.f && !d.vfr) {
            vsapi->setError(out, (filterName + ": variable framerate clip must have fps or vfr specified").c_str());
            vsapi->freeNode(d.node);
            return;
        }

        bool libass = false; // who draws the script: this filter, or libass
        if (filterName == "TextSubMod") {
            const char * renderer = vsapi->propGetData(in, "renderer", 0, &err);
            if (!err && renderer) {
                libass = !_stricmp(renderer, "libass");
                if (!libass && _stricmp(renderer, "vsfiltermod")) {
                    vsapi->setError(out, (filterName + ": renderer must be \"vsfiltermod\" or \"libass\"").c_str());
                    vsapi->freeNode(d.node);
                    return;
                }
            }
        }

        const long refused = vsfm::Refused();
        if (filterName == "TextSubMod")
            d.textsub = new CTextSubVapourSynthFilter { file.get(), charset, fps, libass, &err };
        else
            d.vobsub = new CVobSubVapourSynthFilter { file.get(), &err };
        const bool cut = vsfm::Refused() != refused; // some of its lines may be missing
        if (err || cut) {
            vsapi->setError(out, (filterName + (cut ? ": not enough memory to open " : ": can't open ") + _file).c_str());
            vsapi->freeNode(d.node);
            delete d.textsub;
            delete d.vobsub;
            return;
        }

        d.accurate16bit = vsapi->propGetInt(in, "accurate", 0, &err) != 0;
        if (err)
            d.accurate16bit = false;

        d.blendVideo = filterName == "TextSubMod" && vsapi->propGetInt(in, "blend_video", 0, &err) != 0;
        if (err)
            d.blendVideo = false;
        if (d.textsub) {
            const float hdr = static_cast<float>(vsapi->propGetFloat(in, "hdr", 0, &err));
            const char* const wrong = err ? NULL : d.textsub->SetHdrPass(hdr);
            if (wrong) {
                vsapi->setError(out, (filterName + ": " + wrong).c_str());
                vsapi->freeNode(d.node);
                delete d.textsub;
                return;
            }
        }
        if (d.blendVideo && d.vi->format->colorFamily != cmRGB) {
            vsapi->setError(out, (filterName + ": blend_video needs an RGB clip").c_str());
            vsapi->freeNode(d.node);
            delete d.textsub;
            return;
        }

        vsapi->createFilter(in, out, static_cast<const char *>(userData), vsfilterInit, vsfilterGetFrame, vsfilterFree, fmParallelRequests, 0, ud.release(), core);
    }

    //////////////////////////////////////////
    // Init

    VS_EXTERNAL_API(void) VapourSynthPluginInit(VSConfigPlugin configFunc, VSRegisterFunction registerFunc, VSPlugin *plugin) {
        configFunc("com.holywu.vsfiltermod", "vsfm", "VSFilterMod", VAPOURSYNTH_API_VERSION, 1, plugin);
        registerFunc("TextSubMod",
                     "clip:clip;"
                     "file:data;"
                     "charset:int:opt;"
                     "fps:float:opt;"
                     "vfr:data:opt;"
                     "accurate:int:opt;"
                     "blend_video:int:opt;"
                     "hdr:float:opt;"
                     "renderer:data:opt;",
                     vsfilterCreate, const_cast<char *>("TextSubMod"), plugin);
        registerFunc("VobSub",
                     "clip:clip;"
                     "file:data;"
                     "accurate:int:opt;",
                     vsfilterCreate, const_cast<char *>("VobSub"), plugin);
    }
}

}

UINT_PTR CALLBACK OpenHookProc(HWND hDlg, UINT uiMsg, WPARAM wParam, LPARAM lParam)
{
    switch(uiMsg)
    {
    case WM_NOTIFY:
    {
        OPENFILENAME* ofn = ((OFNOTIFY *)lParam)->lpOFN;

        if(((NMHDR *)lParam)->code == CDN_FILEOK)
        {
            ofn->lCustData = (LPARAM)CharSetList[SendMessage(GetDlgItem(hDlg, IDC_COMBO1), CB_GETCURSEL, 0, 0)];
        }

        break;
    }

    case WM_INITDIALOG:
    {
#ifdef _WIN64
        SetWindowLongPtr(hDlg, GWLP_USERDATA, lParam);
#else
        SetWindowLongPtr(hDlg, GWL_USERDATA, lParam);
#endif

        for(ptrdiff_t i = 0; i < CharSetLen; i++)
        {
            CString s;
            s.Format(_T("%s (%d)"), CharSetNames[i], CharSetList[i]);
            SendMessage(GetDlgItem(hDlg, IDC_COMBO1), CB_ADDSTRING, 0, (LONG)(LPCTSTR)s);
            if(CharSetList[i] == (int)((OPENFILENAME*)lParam)->lCustData)
                SendMessage(GetDlgItem(hDlg, IDC_COMBO1), CB_SETCURSEL, i, 0);
        }

        break;
    }

    default:
        break;
    }

    return FALSE;
}
