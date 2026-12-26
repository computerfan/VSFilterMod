// Render a self-contained AviSynth+ script without registering a filter.
// Build with cl /O2 /EHsc /std:c++17 /Iinclude\avisynth tests\avs_frames.cpp
#define NOMINMAX
#include <windows.h>
#include <avisynth.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <io.h>
#include <string>

const AVS_Linkage* AVS_linkage = nullptr;

static int render(IScriptEnvironment* env, char** args)
{
    const int w=atoi(args[4]), h=atoi(args[5]), n=atoi(args[6]);
    const bool accurate=atoi(args[7])!=0;
    const int crop=atoi(args[8]);
    const bool bytes=std::strcmp(args[9],"pixels")==0;
    const bool clean=std::strcmp(args[1],"-")==0;
    if(!clean) env->Invoke("LoadPlugin",AVSValue(args[1]));
    char script[4096];
    sprintf_s(script,"BlankClip(width=%d, height=%d, length=%d, fps=25, pixel_type=\"%s\", color_yuv=$6088C1)",
              w+crop,h,n+3,args[3]);
    std::string code=script;
    if(crop) code+=".Crop("+std::to_string(crop)+",0,"+std::to_string(w)+","+std::to_string(h)+",align=false)";
    AVSValue input = env->Invoke("Eval",AVSValue(code.c_str()));
    AVSValue values[] = {input,args[2],accurate,true};
    const char* names[] = {nullptr,"file","accurate","utf8"};
    PClip clip = (clean ? input : env->Invoke("TextSubMod",AVSValue(values,4),names)).AsClip();
    const VideoInfo& vi = clip->GetVideoInfo();
    if(w!=vi.width || h!=vi.height || !vi.IsPlanar() || !vi.IsYUV()) return 4;
    if(bytes) _setmode(_fileno(stdout),_O_BINARY);
    else std::puts("frame,milliseconds");
    const int planes[] = { PLANAR_Y, PLANAR_U, PLANAR_V };
    for(int i=0; i<n; ++i)
    {
        const auto start=std::chrono::steady_clock::now();
        PVideoFrame frame=clip->GetFrame(i,env);
        const auto stop=std::chrono::steady_clock::now();
        if(!bytes)
        {
            std::printf("%d,%.6f\n",i,std::chrono::duration<double,std::milli>(stop-start).count());
            continue;
        }
        for(int p:planes)
        {
            const BYTE* src=frame->GetReadPtr(p);
            const int len=frame->GetRowSize(p);
            for(int y=0; y<frame->GetHeight(p); ++y,src+=frame->GetPitch(p))
                if(std::fwrite(src,1,len,stdout)!=(size_t)len) return 5;
        }
    }
    return 0;
}

int main(int argc,char** argv)
{
    if(argc!=10)
    {
        std::fprintf(stderr,"avs_frames DLL|- ASS format width height frames accurate crop pixels|time\n");
        return 1;
    }
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    HMODULE lib=LoadLibraryExW(L"avisynth.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    using Create=IScriptEnvironment*(__stdcall*)(int);
    auto create = lib ? (Create)GetProcAddress(lib,"CreateScriptEnvironment") : nullptr;
    IScriptEnvironment* env = create ? create(AVISYNTH_INTERFACE_VERSION) : nullptr;
    if(!env)
    {
        std::fprintf(stderr,"Install a matching copy of AviSynth+ first.\n");
        return 2;
    }
    AVS_linkage=env->GetAVSLinkage();
    int rc = 3;
    try { rc=render(env,argv); }
    catch(const AvisynthError& e) { std::fprintf(stderr,"%s\n",e.msg); }
    catch(...) { std::fprintf(stderr,"AviSynth+ invocation failed\n"); }
    env->DeleteScriptEnvironment();
    FreeLibrary(lib);
    return rc;
}
