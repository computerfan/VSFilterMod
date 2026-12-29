# libass-vmod Windows x64 播放器 SDK

用 `bin\libass-vmod.dll` 给 64 位播放器增加 VSFilterMod 特效。可以直接调用 C 接口，也可以由已有的 CSRI 宿主加载。同一个 DLL 提供两套接口，无需注册 COM 或修改注册表。使用 AviSynth+、VapourSynth、DirectShow 等宿主时，请查阅源码中的 `docs/libass-vmod.md`，这些宿主使用单独编译的 VSFilterMod 插件。

在不同的 Windows 安装上，同一个中文缺字即使回退到同一字体，字号和基线也可能不同。仅使用系统字体且代码页为 936 时，排版器会用一个固定汉字探测系统的字体关联方式。字幕本身由 HarfBuzz 和 FreeType 排版和生成轮廓。指定默认字体或提供附件字体会跳过这项探测。跨平台对照时请记录实际使用的字体文件。

## 运行示例

解压整个 SDK，用 Visual Studio 2022 的 **x64 Native Tools Command Prompt** 进入包含 `BUILD.txt` 的目录。示例输出到 DLL 所在目录。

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

1. 通过 `vmod_add_font` 和 `vmod_add_png` 提供附件，必要时用 `vmod_set_default_font` 指定字体内部家族名。Windows 可调用系统字体，Web 需要显式提供字体。跨端比较应固定相同的字体文件。即使文件相同，GDI 与 FreeType 的字形轮廓及像素覆盖率仍可能有差异。
2. 完整文件可用 `vmod_load_auto`，UTF-8 字幕和 Matroska 头可用 `vmod_load`。加载失败时原轨道仍可使用。宿主提供的附件会保留到实例销毁。`vmod_track_info` 返回脚本尺寸、当前事件数和结束时间。
3. 流式播放时，按 `ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text` 传入 UTF-8 字幕包，调用 `vmod_push` 并传入起止毫秒。`vmod_discard(ctx, t)` 删除结束时间不晚于 t 的事件。跳转后可调用 `vmod_discard(ctx, -1)` 清空事件，再由解复用器重送相关包。
4. `vmod_render` 使用宿主缓冲区。`VMOD_OVERLAY` 覆盖为透明字幕层。`VMOD_ON_VIDEO` 直接在不透明视频上合成，输出 alpha 为 255。玻璃折射及读取视频像素的脚本需要后者和真实视频帧。`vmod_reads_video` 报告最近一次绘制是否读取背景。
5. `vmod_render_region` 仅输出当前透明字幕的紧密矩形，右、下边界不包含在内，每行字节数为 `4 * (right - left)`。指针由渲染器持有，下一次绘制或销毁后失效。空帧返回空指针。每帧都应擦除上一个矩形，包括遇到空帧时。

CSRI 用 `csri_renderer_byname("libass_vmod", NULL)` 选取渲染器，打开后先调用 `csri_request_fmt`。`CSRI_F_BGRA` 沿用 VSFilterMod 的预乘 BGR 和反向透明度，第四字节 255 表示全透明。`CSRI_F_BGR_`、`CSRI_F_RGB_` 用于视频合成。`CSRI_EXT_STREAM_ASS` 支持 `init_stream`、`push_packet` 和 `discard`。`discard(inst, 0)` 按已渲染的最晚时间释放过期事件，`discard(inst, 1)` 清空所有事件。关闭时调用 `csri_close`。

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

## 核对画面和性能

[画面差异排查指南](libass-vmod-diagnostics.zh-CN.md) 列出了播放器时间、标签、实际字形、遮罩和 GPU 的源码入口与复现命令。混排时系统缺字回退可能改变字形。投影和遮罩另用 5 种镜头及动态视场角核对边缘。

在解压的源码根目录中，用 64 位 Python 3.10 或更新版本及 NumPy 复测。从同一份 `computerfan/master` 提交构建两份参照 DLL。纯 CPU 版用 `/p:VSFMEnableGPU=false`，另一份用默认的 x64 构建。以下示例假设它们分别在 `mainline\cpu-x64\VSFilterMod.dll` 和 `mainline\x64\VSFilterMod.dll`，待测版在 `sdk\bin\libass-vmod.dll`。每次测量使用新的输出文件名。

```bat
python src\libass-vmod\tests\compare_win64.py --set tags --mainline mainline --sdk sdk\bin\libass-vmod.dll --mode off --engines cpu sdk --high-qos --rounds 7 --positive --check-effect --out cpu.jsonl
python src\libass-vmod\tests\compare_win64.py --set tags --mainline mainline --sdk sdk\bin\libass-vmod.dll --mode auto --engines auto sdk --high-qos --rounds 7 --positive --check-effect --out auto.jsonl
python src\libass-vmod\tests\summarize_win64.py cpu.jsonl auto.jsonl --output results --limit 1.10 --strict
```

每个标签在同一幅 1920 × 1080 的 BGRx 画面上预热 6 帧，再按 30 fps 取 36 帧。两份 DLL 的调用顺序轮换，只计 `csri_render`。每轮先求有效帧平均耗时，再取多轮中位数。`results\tags.csv` 列出各标签两种模式的耗时和像素差异。`--strict` 会在任何一项的未取整耗时比超过 1.10 时返回非零。计时与画面分别检查。移除标签的效果对照在计时之外执行，`\hdr` 另用 C 接口开启 HDR 核对。

主线默认关闭 GPU。自动组在测试进程内设置 `VSFILTERMOD_GPU_BACKEND=auto` 和 `LIBASS_VMOD_GPU=auto`，不修改播放器设置。自动模式允许回退到 CPU。需要确认粒子和噪声实际提交时，另开进程加 `--trace`，不要把日志轮次计入速度。

下面的测试将每个标签与 14 组效果分别组合，覆盖旋转、动画、卡拉 OK、遮罩、光照、中文、竖排、小字号粗体、逐字装饰线和中西文混排等情况。其中三组会替换为中文文本，因此跳过 Windows-1251 的 `\fe` 用例。默认时间轴包括回退和重复定位。`--controls` 分别在两个渲染器中移除被测标签，检查组合后效果是否仍然可见。`--replay` 只重跑出现差异的场景，保留原时间轴和分辨率。每帧的 `delta` 依次记录四通道不一致像素数、RGB 不一致像素数、最大 RGB 误差和第 4 字节最大误差。

```bat
python src\libass-vmod\tests\combined_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --controls --out mix.jsonl
python src\libass-vmod\tests\combined_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --controls --replay mix.jsonl --out retry.jsonl
```

给 `combined_win64.py` 加上 `--themes projection` 可单测关闭辉光后的光束。以下 1080p 计时包含全部 15 组效果，还为长行移出画面的四组 `\q` 增加短行对照。汇总检查全部 2,011 项的像素。如果主线在有效计时帧中始终没有可见输出，该项只比较像素，不判速度。

```bat
python src\libass-vmod\tests\compare_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --set tags --positive --combinations --mode off --engines cpu sdk --warmup 4 --frames 10 --rounds 3 --high-qos --out mix-cpu.jsonl
python src\libass-vmod\tests\compare_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --set tags --positive --combinations --mode auto --engines auto sdk --warmup 4 --frames 10 --rounds 3 --high-qos --out mix-auto.jsonl
python src\libass-vmod\tests\summarize_win64.py mix-cpu.jsonl mix-auto.jsonl --combinations --output mix-results --limit 1.10 --strict
```

在上述三条命令中都加上 `--bloom-fades`，换用新的输出文件名，并把两条渲染命令的预热和计时分别设为 6 帧和 36 帧，即可单测辉光与 `\fad`、`\fade` 的 12 个组合。结果写入 `bloom-fades.csv` 和 `bloom-fades.json`。样例包括灰色、相差一级的近灰色、彩色、渐变、动态变色及局部裁剪。另可用下面的命令检查缓存变化、回退和重复定位。

```bat
python src\libass-vmod\tests\combined_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --themes glow-red glow-gray glow-tint glow-gradient glow-ramp glow-clip --names fad fade --size 1919x1079 --times 1040 2117 3440 4220 4220 4470 1820 2117 --controls --strict --out glow-seek.jsonl
```

还可以随机组合多行字幕、遮罩、镜头和景深。以下命令每组生成 512 条脚本，四组共 2,048 条，每条取 7 帧。重放时会核对脚本、背景和采样时间。日志保留每条脚本的随机种子、序号和两个 DLL 的校验值。

```bat
python src\libass-vmod\tests\random_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --seed 1517 --cases 512 --out random.jsonl
python src\libass-vmod\tests\random_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --replay random.jsonl --out random-retry.jsonl --strict
```

下面两项测试分别检查首次使用和密集粒子的快门舍入。第一项在独立进程内依次渲染空帧、矢量、文字和大范围模糊，并反向跳转。第二项用独立库的 CPU 输出核对 Vulkan 的每个字节和绘制边界，包含缩放、旋转、裁剪、切换设备和动态推送字幕。两条命令均需支持相应功能的 Vulkan 设备。纯 CPU 构建可以单独运行第一条并去掉 `--vulkan`。

```bat
python src\libass-vmod\tests\first_use.py sdk\bin\libass-vmod.dll --vulkan --stack-kib 256
python src\libass-vmod\tests\gpu_particles.py sdk\bin\libass-vmod.dll
```

## 从源码构建

`BUILD.txt` 记录版本和 Git 提交，`SHA256SUMS` 记录包内文件的 SHA-256。`LICENSE`、`licenses\` 和 `source.zip` 随包提供。解压 `source.zip`，从源码根目录执行以下命令。使用 Visual Studio 2022 x64、CMake 3.20 或更新版本以及 Ninja。要编入 Vulkan，请在配置前安装 Vulkan SDK。仅需要 CPU 时可在第一条命令末尾添加 `-DVMOD_VULKAN=OFF`。

```bat
cmake -S src/libass-vmod -B build-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-native
ctest --test-dir build-native --output-on-failure
cmake --install build-native --prefix dist
```

`dist` 内包含 DLL、导入库和头文件。更多说明见源码中的 `docs/libass-vmod.md`。
