// Render interop.py --keep fixtures on another machine without Python or Node.
// The reference includes the original script, in-memory assets and RGBA pixels.
#include "libass-vmod.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

static std::vector<unsigned char> read(const std::string& file)
{
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    const std::streamoff size = stream.tellg();
    if (size < 1 || size > 64*1024*1024) throw std::runtime_error("cannot read " + file);
    std::vector<unsigned char> data(static_cast<size_t>(size));
    if (!stream.seekg(0).read(reinterpret_cast<char*>(data.data()), size))
        throw std::runtime_error("truncated " + file);
    return data;
}

static void check(int status)
{
    if (status) throw std::runtime_error(vmod_status(status));
}

int main(int argc, char** argv)
try
{
    if (argc != 2) throw std::runtime_error("usage: vmod-replay <interop fixture directory>");
    const std::string dir = std::string(argv[1]) + "/";
    std::ifstream cases(dir + "cases.txt");
    int width, height, count;
    if (!(cases >> width >> height >> count) || width < 1 || height < 1 || width > 4096 ||
        height > 4096 || count < 1 || count > 10000)
        throw std::runtime_error("invalid cases.txt");
    std::unique_ptr<Vmod, decltype(&vmod_destroy)> renderer(vmod_create(), &vmod_destroy);
    Vmod* ctx = renderer.get();
    if (!ctx) throw std::bad_alloc();
    const auto font = read(dir + "grid.ttf"), png = read(dir + "tiles.png");
    check(vmod_add_font(ctx, "grid.ttf", font.data(), font.size()));
    check(vmod_add_png(ctx, "tiles.png", png.data(), png.size()));
    check(vmod_set_default_font(ctx, "Vmod Interop"));
    std::vector<unsigned char> pixels(4u * width * height);
    int failed = 0;
    for (int n = 0; n < count; ++n)
    {
        std::string name;
        int time, video;
        if (!(cases >> name >> time >> video) || name.find_first_of("./\\:") != std::string::npos)
            throw std::runtime_error("invalid case");
        const auto script = read(dir + name + ".ass"), expected = read(dir + name + ".rgba");
        if (expected.size() != pixels.size()) throw std::runtime_error("invalid frame size");
        for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<unsigned char>(i);
        check(vmod_load(ctx, script.data(), script.size()));
        VmodRect rect{};
        check(vmod_render(ctx, time, pixels.data(), pixels.size(), width, height, width * 4,
                          VMOD_RGBA, video, &rect));
        if (*vmod_warning(ctx) || (video && !vmod_reads_video(ctx)) ||
            rect.right <= rect.left || rect.bottom <= rect.top)
            throw std::runtime_error(name + ": invalid frame or warning " + vmod_warning(ctx));
        if (pixels == expected) continue;
        int changed = 0, maxError = 0;
        for (size_t i = 0; i < pixels.size(); ++i) {
            changed += pixels[i] != expected[i];
            maxError = std::max(maxError, std::abs(int(pixels[i]) - int(expected[i])));
        }
        std::cerr << name << ": " << changed << " changed bytes, max error " << maxError << '\n';
        ++failed;
    }
    std::cout << count - failed << "/" << count << " exact RGBA frames\n";
    return failed ? 1 : 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
