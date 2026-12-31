# libass-vmod 独立库（Windows x64）

[English](libass-vmod-library.md)

> r5.3.1-vmod.1 新增，作者 qwe7989199（[#13](https://github.com/computerfan/VSFilterMod/pull/13)）。

`libass-vmod.dll` 让 64 位播放器或其他程序显示带 [VSFilterMod 特效](tags.md)的字幕。可以直接调用 C 接口，也可以由已有的 CSRI 宿主加载，同一个 DLL 提供两套接口，无需注册 COM 或修改注册表。它需要[从源码构建](#从源码构建)，发布包中没有。

要在 Aegisub、AviSynth、VapourSynth 或 DirectShow 播放器中使用这个渲染器，请用 `VSFilterMod.dll`，它[已经包含](libass-vmod.zh-CN.md#选用方法)在内。

在不同的 Windows 安装上，同一个中文缺字即使回退到同一字体，字号和基线也可能不同。仅使用系统字体且代码页为 936 时，排版器会用一个固定汉字探测系统的字体关联方式。字幕本身由 HarfBuzz 和 FreeType 排版和生成轮廓。指定默认字体或提供附件字体会跳过这项探测。跨平台对照时请记录实际使用的字体文件。

## 运行示例

先按[下文](#从源码构建)构建并打包，得到 SDK 压缩包。解压整个 SDK，用 Visual Studio 2022 的 **x64 Native Tools Command Prompt** 进入包含 `BUILD.txt` 的目录。示例输出到 DLL 所在目录。

```bat
cl /nologo /std:c11 /utf-8 /W4 /Iinclude examples\stream.c lib\ass-vmod.lib /Febin\stream.exe
bin\stream.exe
cl /nologo /std:c11 /utf-8 /W4 /Iinclude examples\smoke.c lib\ass-vmod.lib /Febin\smoke.exe
bin\smoke.exe
bin\smoke.exe C:\Windows\Fonts\arial.ttf
```

`stream.c` 对同一条 Matroska 字幕分别调用 C 和 CSRI。它在彩色画面上绘制运动的矢量图和玻璃折射，验证倒序行、行尾填充、回跳和字幕包清理。九次绘制均通过时输出 `C and CSRI agree`。`smoke.c` 检查完整 ASS、透明叠加、局部更新和错误处理。最后一条命令可选，可以换成自己的 TTF 文件。随包不分发系统字体。

## 接入播放器

| 接口 | 时间单位 | 输入与输出 |
|---|---|---|
| C，`include\libass-vmod.h` | 毫秒 | 由宿主传入正的字节行距，支持 RGBA、BGRA、直通和预乘 alpha |
| CSRI，`include\csri.h` 和 `include\csri\stream.h` | 秒 | 支持 `CSRI_F_BGR_`、`CSRI_F_RGB_` 和 `CSRI_F_BGRA`，行距可为负，指针指向画面顶行 |

C 调用者链接 `lib\ass-vmod.lib`，运行时把 DLL 放到播放器可加载的位置。每条轨道用 `vmod_create` 建立独立实例，同一实例上的调用应当串行执行。检查函数返回值，`VMOD_OK` 表示成功。`vmod_status` 可将错误码转换为文字，`vmod_warning` 提供字幕警告。完成时调用 `vmod_destroy`。

1. 通过 `vmod_add_font` 和 `vmod_add_png` 提供附件，必要时用 `vmod_set_default_font` 指定字体内部家族名。缺少的字体由各系统自行替代：Windows 上与 VSFilterMod 的默认渲染器一样使用 GDI 选出的字体，Linux 上由 Fontconfig 选择，macOS 上由 CoreText 选择，Web 只能使用显式提供的字体。跨端比较应固定相同的字体文件。
2. 完整文件可用 `vmod_load_auto`，UTF-8 字幕和 Matroska 头可用 `vmod_load`。加载失败时原轨道仍可使用。宿主提供的附件会保留到实例销毁。`vmod_track_info` 返回脚本尺寸、当前事件数和结束时间。
3. 流式播放时，按 `ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text` 传入 UTF-8 字幕包，调用 `vmod_push` 并传入起止毫秒。`vmod_discard(ctx, t)` 删除结束时间不晚于 t 的事件。跳转后可调用 `vmod_discard(ctx, -1)` 清空事件，再由解复用器重送相关包。
4. `vmod_set_video` 告知帧率（[`\motionblur`](tags.md#flat-line-motion-blur) 和 [`\shutter`](tags.md#motion-blur-shutter) 需要）。传入 0 时使用脚本的 `VideoFPS`，脚本没有写明则按 25 计算。第二个参数大于 1 时，绘制 [HDR 压制](hdr.md#burning-into-a-video)所需的额外亮度，数值为最高亮度与普通视频白色之比。
5. `vmod_render` 使用宿主缓冲区。`VMOD_OVERLAY` 覆盖为透明字幕层。`VMOD_ON_VIDEO` 直接在不透明视频上合成，输出 alpha 为 255。玻璃折射及读取视频像素的脚本需要后者和真实视频帧。`vmod_reads_video` 报告最近一次绘制是否读取背景。在支持 AVX2 的 64 位 Windows 上，缓冲区行距等于宽度的四倍、起始地址按 4 字节对齐时，带有铺满画面的不透明纯色底的场景会直接画入该缓冲区，不再多一次复制。
6. `vmod_render_region` 仅输出当前透明字幕的紧密矩形，右、下边界不包含在内，每行字节数为 `4 * (right - left)`。指针由渲染器持有，下一次绘制或销毁后失效。空帧返回空指针。每帧都应擦除上一个矩形，包括遇到空帧时。

CSRI 用 `csri_renderer_byname("libass_vmod", NULL)` 选取渲染器，`libass-vmod` 和 `libass-vmod_textsub` 两个名称同样有效。打开后先调用 `csri_request_fmt`。`CSRI_F_BGRA` 沿用 VSFilterMod 的预乘 BGR 和反向透明度，第四字节 255 表示全透明。`CSRI_F_BGR_`、`CSRI_F_RGB_` 用于视频合成。`CSRI_EXT_STREAM_ASS` 支持 `init_stream`、`push_packet` 和 `discard`。`discard(inst, 0)` 按已渲染的最晚时间释放过期事件，`discard(inst, 1)` 清空所有事件。关闭时调用 `csri_close`。

正向 `CSRI_F_BGR_` 缓冲区在行距等于宽度的四倍、起始地址按 4 字节对齐时可以原地绘制。C 接口在支持 AVX2 的机器上也能对符合这些条件的全不透明 BGRA 视频使用这条路径。渲染器把最后一批普通文字留到字体和渲染状态检查通过后才写入。需要提前写入的部分会先备份原值，出错时恢复。带行尾填充、倒序行和需要颜色转换的输入仍可使用。

## 粒子程序

MSVC x64 构建默认启用 WAMR Fast JIT。它在 CPU 上运行字幕中经过校验的粒子程序，并保留指令计数。系统禁止生成动态代码、代码缓存不可用或编译失败时，运行时可以使用解释器。无需更改 Windows 的安全设置。若要构建不含 JIT 的独立库，配置 CMake 时加上 `-DVMOD_FAST_JIT=OFF`。

## 可选 Vulkan 加速

默认使用 CPU。查看 `BUILD.txt` 确认是否编入 Vulkan。带 Vulkan 的版本在运行时加载驱动提供的 Vulkan 库，播放器无需安装开发 SDK。在支持 Vulkan 的机器上可以运行以下检查。

```bat
bin\stream.exe --gpu
```

这项检查要求 C 实例确实执行 GPU 滤镜，且没有回退。应用中使用 `vmod_set_gpu`，`VMOD_GPU_AUTO` 只加速适合的大任务，`VMOD_GPU_PREFER` 也尝试较小任务。设备不可用时保留 CPU 路径。`vmod_gpu_features` 报告可加速的滤镜，包括 `\blur`、`\xblur`、`\yblur`、`\be` 以及支持双精度的设备上的部分噪声填充。`vmod_gpu_passes` 和 `vmod_gpu_fallbacks` 分别记录 GPU 执行和回退次数。小任务主动留在 CPU 不算回退。

对独立 CSRI 宿主，可以在打开字幕前给该进程设置 `LIBASS_VMOD_GPU=auto` 或 `LIBASS_VMOD_GPU=on`。如需禁止 CSRI 从本机路径读取字幕引用的图片，设置 `LIBASS_VMOD_LOCAL_IMAGES=0`。无需更改系统环境变量。

在 Win64 的独立 CSRI 入口中，自动模式到第一个适合加速的任务才尝试打开 Vulkan。强制模式和通过 C 接口显式调用 `vmod_set_gpu` 时仍立即尝试打开设备。没有文字的帧可跳过字形引擎初始化。因此，首次需要文字或 Vulkan 的帧可能承担初始化开销。测试启动延迟时请分开记录打开、首个文字帧和首个大型滤镜帧。

当 `vmod_gpu_features` 返回值包含 `VMOD_GPU_PARTICLES` 时，设备可处理密集运动矢量图形。此路径要求 x64、AVX2 和支持双精度的 Vulkan 设备。自动模式在有至少 16,384 个符合条件的运动图形时考虑使用 GPU。着色器在后台准备，等待期间继续由 CPU 绘制。首次启用时核对 CPU 结果和绘制范围，发现不一致即保留 CPU 结果。小批次、复杂混合和其他不符合条件的内容走原有路径。

这个标志与 `sand.ass` 和 `splash.ass` 使用的粒子程序是两回事。粒子位置仍在 CPU 上计算。要确定某帧实际用了 GPU，请比较渲染前后的 `vmod_gpu_passes`。

以上设置与[滤镜的 GPU 设置](graphics-card.zh-CN.md)无关，独立库不读取后者。

## 从源码构建

`BUILD.txt` 记录版本和 Git 提交，`SHA256SUMS` 记录包内文件的 SHA-256。`LICENSE`、`licenses\` 和 `source.zip` 随包提供。解压 `source.zip`，从源码根目录执行以下命令。使用 Visual Studio 2022 x64、CMake 3.20 或更新版本以及 Ninja。要编入 Vulkan，请在配置前安装 Vulkan SDK。仅需要 CPU 时可在第一条命令末尾添加 `-DVMOD_VULKAN=OFF`。

```bat
cmake -S src/libass-vmod -B build-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-native
ctest --test-dir build-native --output-on-failure
cmake --install build-native --prefix dist
```

在干净的 Git 工作区中运行 `python src/libass-vmod/tools/package_win64.py build-native bin/libass-vmod-win64` 可打包为 SDK。

`dist` 内包含 DLL、导入库和头文件。其他选项见英文说明 [libass-vmod-library.md](libass-vmod-library.md#building)。

与滤镜自己的渲染器对照的方法和结果见[画面差异排查](libass-vmod-diagnostics.zh-CN.md)。
