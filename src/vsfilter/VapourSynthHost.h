// Included after the existing API 3 entry point. Keep each host ABI in its own namespace.
// Both C headers declare a core loader with the same C symbol but incompatible
// return types. The plugin only uses the API pointer supplied by its host.
#undef VAPOURSYNTH_API_MAJOR
#undef VAPOURSYNTH_API_MINOR
#undef VAPOURSYNTH_API_VERSION
namespace VapourSynth4 {
#define getVapourSynthAPI getVapourSynthAPI4
#include <VapourSynth4.h>
#undef getVapourSynthAPI

    struct Host4 {
        using Api = VSAPI;
        using Map = VSMap;
        using Frame = VSFrame;
        using Node = VSNode;
        using Core = VSCore;
        using Context = VSFrameContext;
        using Info = VSVideoInfo;
        const Api* api;
        Node* input(const Map* m) const { return api->mapGetNode(m, "clip", 0, nullptr); }
        const Map* props(const Frame* f) const { return api->getFramePropertiesRO(f); }
        const char* data(const Map* m, const char* key) const {
            int err;
            return api->mapGetData(m, key, 0, &err);
        }
        int integer(const Map* m, const char* key, int fallback) const {
            int err;
            int result = api->mapGetIntSaturated(m, key, 0, &err);
            return err ? fallback : result;
        }
        float number(const Map* m, const char* key, float fallback) const {
            int err;
            float result = static_cast<float>(api->mapGetFloat(m, key, 0, &err));
            return err ? fallback : result;
        }
        int range(const Map* m) const {
            // API 4.2 changed the property name and inverted its values.
            int value = integer(m, "_Range", -1);
            return value == 0 || value == 1 ? 1-value : integer(m, "_ColorRange", -1);
        }
        void error(Map* out, const char* msg) const { api->mapSetError(out, msg); }
        const VSVideoFormat* format(const Info* vi) const { return &vi->format; }
        static constexpr int rgb = cfRGB, yuv = cfYUV, integerSample = stInteger;
        static constexpr int request = arInitial, ready = arAllFramesReady;
    };
}

namespace VapourSynth {
    class TextFilter final : public CTextSubFilter {
    public:
        TextFilter(const wchar_t* file, int charset, float fps, bool libass)
            : CTextSubFilter(CString(file), charset, fps, libass) {}
        bool opened() const { return m_pSubPicProvider != nullptr; }
    };
    class BitmapFilter final : public CVobSubFilter {
    public:
        explicit BitmapFilter(const wchar_t* file) : CVobSubFilter(CString(file)) {}
        bool opened() const { return m_pSubPicProvider != nullptr; }
    };

    template<class Host>
    struct VideoFilter {
        using Api = typename Host::Api;
        using Map = typename Host::Map;
        using Frame = typename Host::Frame;
        using Core = typename Host::Core;
        using Context = typename Host::Context;
        Host host;
        typename Host::Node* node;
        const typename Host::Info* vi;
        float fps = -1;
        int type = 0;
        bool accurate = false;
        bool direct = false;
        std::unique_ptr<VFRTranslator> timecodes;
        std::unique_ptr<TextFilter> text;
        std::unique_ptr<BitmapFilter> bitmap;

        VideoFilter(const Api* api, const Map* in) : host{api}, node(host.input(in)), vi(api->getVideoInfo(node)) {}
        ~VideoFilter() { host.api->freeNode(node); }
        VideoFilter(const VideoFilter&) = delete;
        VideoFilter& operator=(const VideoFilter&) = delete;

        std::string configure(const Map* in, bool subtitle)
        {
            const auto* fmt = host.format(vi);
            if(!fmt || vi->width <= 0 || vi->height <= 0 || fmt->sampleType != Host::integerSample ||
               fmt->numPlanes != 3)
                return "a constant integer RGB or YUV format is required";

            if(fmt->colorFamily == Host::rgb && fmt->bitsPerSample == 8 && vi->width <= INT_MAX/4)
                type = MSP_RGB32;
            else if(fmt->colorFamily == Host::yuv && (fmt->bitsPerSample == 8 ||
                    fmt->bitsPerSample == 10 || fmt->bitsPerSample == 16) &&
                    fmt->subSamplingW <= 1 && fmt->subSamplingH <= fmt->subSamplingW)
                type = !fmt->subSamplingW ? MSP_YV24 : fmt->subSamplingH ? MSP_YV12 : MSP_YV16;
            else
                return "only RGB24 and YUV 4:2:0, 4:2:2, 4:4:4 with 8, 10 or 16 bits are supported";

            accurate = host.integer(in, "accurate", 0) != 0;
            direct = subtitle && host.integer(in, "blend_video", 0) != 0;
            if(direct && type != MSP_RGB32) return "blend_video needs an RGB clip";
            const float rate = host.number(in, "fps", -1.f);
            fps = rate > 0.f || !vi->fpsNum ? rate : static_cast<float>(vi->fpsNum) / vi->fpsDen;
            if(const char* vfr = host.data(in, "vfr")) {
                timecodes.reset(GetVFRTranslator(vfr));
                if(!timecodes) return "cannot read timecodes";
            }
            if(!(fps > 0.f) && !timecodes) return "variable framerate clip must have fps or vfr specified";

            const char* name = host.data(in, "file");
            if(!name || !*name) return "empty subtitle path";
            auto file = Utf8ToWideChar(name);
            const long refused = vsfm::Refused();
            if(subtitle) {
                const char* renderer = host.data(in, "renderer");
                bool libass = renderer && !_stricmp(renderer, "libass");
                if(renderer && !libass && _stricmp(renderer, "vsfiltermod"))
                    return "renderer must be \"vsfiltermod\" or \"libass\"";
                const int charset = host.integer(in, "charset", DEFAULT_CHARSET);
                text = std::make_unique<TextFilter>(file.get(), charset, rate, libass);
                if(vsfm::Refused() != refused) return std::string("not enough memory to open ") + name;
                if(!text->opened()) return std::string("can't open ") + name;
                if(const char* wrong = text->SetHdrPass(host.number(in, "hdr", 0.f))) return wrong;
                text->UseGpu(host.integer(in, "gpu", 0) != 0);
            } else {
                bitmap = std::make_unique<BitmapFilter>(file.get());
                if(vsfm::Refused() != refused) return std::string("not enough memory to open ") + name;
                if(!bitmap->opened()) return std::string("can't open ") + name;
            }
            return {};
        }

        CFilter* renderer() const
        {
            return text ? static_cast<CFilter*>(text.get()) : static_cast<CFilter*>(bitmap.get());
        }


        // RGB24 in VapourSynth is planar. TextSub's RGB32 workspace is bottom-up.
        // fmParallelRequests serializes the Ready phase for this filter instance.
        std::unique_ptr<uint8_t[]> rgb;
        void renderRGB(const Frame* src, Frame* dst, REFERENCE_TIME when)
        {
            const int w = vi->width, h = vi->height;
            const Api* api = host.api;
            const int pitch = w*4;
            if(static_cast<size_t>(h) > SIZE_MAX/static_cast<size_t>(pitch)) throw std::bad_alloc();
            if(!rgb) rgb.reset(new uint8_t[static_cast<size_t>(pitch)*h]);
            const uint8_t* planes[3];
            uint8_t* out[3];
            ptrdiff_t inputPitch[3], outputPitch[3];
            for(int p=0; p<3; ++p) {
                planes[p] = api->getReadPtr(src, p);
                inputPitch[p] = api->getStride(src, p);
                out[p] = api->getWritePtr(dst, p);
                if(!planes[p] || !out[p]) throw std::bad_alloc();
                outputPitch[p] = api->getStride(dst, p);
            }
            for(int y=0; y<h; ++y) {
                uint8_t* row = rgb.get() + static_cast<size_t>(h-y-1)*pitch;
                for(int x=0; x<w; ++x) {
                    row[x*4] = planes[2][x];
                    row[x*4+1] = planes[1][x];
                    row[x*4+2] = planes[0][x];
                    row[x*4+3] = 0;
                }
                for(int p=0; p<3; ++p) planes[p] += inputPitch[p];
            }
            SubPicDesc pic{};
            pic.w = w; pic.h = h; pic.pitch = pitch;
            pic.bits = rgb.get(); pic.bpp = 32; pic.type = MSP_RGB32;
            if(direct) renderer()->RenderDirect(pic, when, fps);
            else renderer()->Render(pic, when, fps);
            for(int y=0; y<h; ++y) {
                const uint8_t* row = rgb.get() + static_cast<size_t>(h-y-1)*pitch;
                for(int x=0; x<w; ++x) {
                    out[2][x] = row[x*4];
                    out[1][x] = row[x*4+1];
                    out[0][x] = row[x*4+2];
                }
                for(int p=0; p<3; ++p) out[p] += outputPitch[p];
            }
        }

        struct Release {
            const Api* api;
            void operator()(const Frame* f) const { api->freeFrame(f); }
        };
        const Frame* draw(int n, Context* ctx, Core* core)
        {
            const Api* api = host.api;
            std::unique_ptr<const Frame, Release> src(api->getFrameFilter(n, node, ctx), Release{api});
            if(!src) return nullptr;
            if(text && text->WantsVideoMatrix()) {
                const Map* props = host.props(src.get());
                text->SetVideoMatrix(host.integer(props, "_Matrix", -1), host.range(props), vi->width, vi->height);
            }
            const REFERENCE_TIME when = timecodes ?
                timecodes->TicksFromFrameNumber(n) :
                static_cast<REFERENCE_TIME>(TicksOfFrame(n, fps, vi->fpsNum, vi->fpsDen));
            // Keep the input alive across retries, as the API 3 and AviSynth hosts do.
            for(Whole whole;;) {
                try {
                    const Frame* result = renderFrame(src.get(), when, core, ctx, whole);
                    if(!result || whole.Is()) return result;
                    api->freeFrame(result);
                } catch(const std::bad_alloc&) {}
                renderer()->Forget();
                if(!whole.Again()) {
                    api->setFilterError("VSFilterMod: not enough memory to draw the subtitles",ctx);
                    return nullptr;
                }
            }
        }

        const Frame* renderFrame(const Frame* input, REFERENCE_TIME when, Core* core, Context* ctx, const Whole& whole)
        {
            const Api* api = host.api;
            CComPtr<ISubPic> sub;
            CRect r;
            if(type != MSP_RGB32) {
                if(!renderer()->Picture(type, vi->width, vi->height, when, sub, r)) return api->addFrameRef(input);
                r &= CRect(0, 0, vi->width, vi->height);
                if(r.IsRectEmpty()) return api->addFrameRef(input);
            }
            // All three planes are written. Allocate once with the original
            // properties instead of detaching three shared planes on first write.
            const auto* format = host.format(vi);
            std::unique_ptr<Frame, Release> dst(api->newVideoFrame(format, vi->width, vi->height, input, core),
                                                Release{api});
            if(!dst) throw std::bad_alloc();
            if(type == MSP_RGB32) {
                renderRGB(input, dst.get(), when);
            } else {
                ::vsfm::PlanarTarget target;
                target.width = vi->width;
                target.height = vi->height;
                target.type = type;
                const uint8_t* src[3];
                ptrdiff_t strides[3];
                size_t bytes[3];
                for(int p=0; p<3; ++p) {
                    src[p] = api->getReadPtr(input, p);
                    strides[p] = api->getStride(input, p);
                    bytes[p] = size_t(vi->width >> (p ? format->subSamplingW : 0)) * format->bytesPerSample;
                    target.data[p] = api->getWritePtr(dst.get(), p);
                    if(!target.data[p]) throw std::bad_alloc();
                    auto stride = api->getStride(dst.get(), p);
                    if(!src[p] || stride > INT_MAX || stride < 0 || strides[p] < 0 ||
                       static_cast<size_t>(stride) < bytes[p] || static_cast<size_t>(strides[p]) < bytes[p]) {
                        api->setFilterError("VSFilterMod: unsupported plane stride", ctx);
                        return nullptr;
                    }
                    target.pitch[p] = static_cast<int>(stride);
                }
                // A band boundary is always even for 4:2:0. Worker threads
                // access disjoint rows, with no calls back into the host.
                ::vsfm::ParallelRows(vi->height, vi->width, [&](int lo, int hi) {
                    for(int p=0; p<3; ++p) {
                        const int shift = p ? format->subSamplingH : 0;
                        for(int y=lo>>shift; y<(hi>>shift); ++y)
                            memcpy(target.data[p] + ptrdiff_t(y)*target.pitch[p],
                                   src[p] + ptrdiff_t(y)*strides[p], bytes[p]);
                    }
                }, 64, 1048576);
                if(!target.Draw(sub, r, format->bitsPerSample, accurate)) {
                    if(!whole.Is()) throw std::bad_alloc();
                    api->setFilterError("Subtitle YUV blend failed", ctx);
                    return nullptr;
                }
            }
            return dst.release();
        }

        static const Frame* VS_CC get(int n, int reason, void* data, void**, Context* ctx, Core* core, const Api* api)
        {
            auto* d = static_cast<VideoFilter*>(data);
            if(reason == Host::request) api->requestFrameFilter(n, d->node, ctx);
            if(reason == Host::ready) {
                try { return d->draw(n, ctx, core); }
                catch(...) { api->setFilterError("VSFilterMod: rendering failed", ctx); }
            }
            return nullptr;
        }
        static void VS_CC destroy(void* data, Core*, const Api*)
        {
            delete static_cast<VideoFilter*>(data);
        }
        static std::unique_ptr<VideoFilter> open(const Map* in, Map* out, const char* name, const Api* api)
        {
            try {
                auto d = std::make_unique<VideoFilter>(api, in);
                const auto error = d->configure(in, !strcmp(name, "TextSubMod"));
                if(error.empty()) return d;
                d->host.error(out, (std::string(name) + ": " + error).c_str());
            } catch(...) {
                Host{api}.error(out, "VSFilterMod: initialization failed");
            }
            return nullptr;
        }
    };

}

namespace VapourSynth4 {
    using Filter4 = VapourSynth::VideoFilter<Host4>;
    static void VS_CC create(const VSMap* in, VSMap* out, void* arg, VSCore* core, const VSAPI* api)
    {
        const char* name = static_cast<const char*>(arg);
        auto d = Filter4::open(in, out, name, api);
        if(!d) return;
        // Keep the host's ordinary input cache as in the API 3 path. Bypassing
        // it adds allocation churn on short sequential YUV clips in R79/R82.
        const VSFilterDependency input{d->node, rpGeneral};
        const VSVideoInfo* info = d->vi;
        api->createVideoFilter(out, name, info, Filter4::get, Filter4::destroy,
                               fmParallelRequests, &input, 1, d.release(), core);
    }

    VS_EXTERNAL_API(void) VapourSynthPluginInit2(VSPlugin* plugin, const VSPLUGINAPI* api)
    {
        if(!api->configPlugin("com.holywu.vsfiltermod", "vsfm", "VSFilterMod",
                             VS_MAKE_VERSION(VERSION_MAJOR, VERSION_MINOR), VAPOURSYNTH_API_VERSION, 0, plugin))
            return;
        api->registerFunction("TextSubMod", "clip:vnode;file:data;charset:int:opt;fps:float:opt;vfr:data:opt;"
            "accurate:int:opt;blend_video:int:opt;hdr:float:opt;renderer:data:opt;gpu:int:opt;",
            "clip:vnode;", create, const_cast<char*>("TextSubMod"), plugin);
        api->registerFunction("VobSub", "clip:vnode;file:data;accurate:int:opt;",
            "clip:vnode;", create, const_cast<char*>("VobSub"), plugin);
    }
}
