# libass-vmod 画面差异排查

以下检查使用 [computerfan/VSFilterMod 的 490ea8c](https://github.com/computerfan/VSFilterMod/tree/490ea8cb6e817417f3bc624d6526b0d2aa94b366) 和 2026-12-29 的 Windows x64 测试机。各接口共享一份字幕解析和特效代码。最终像素还取决于实际字形、作业顺序、编译器和数学库。

## 区分字体选择和数值舍入

**系统选字和字形。** ASS 写的是家族名。同一行里缺少的汉字可能从另一款字体获取。Windows 的 GDI 和 DirectWrite 可以选到不同文件，浏览器只看传入的字体。复现时请同时固定常规、粗体、斜体和缺字回退文件、附件顺序、默认家族，并记录各文件的 SHA-256。字体集合还要看具体子字体。用同一主文件不能证明每个字形都相同。

本机的 924 帧字体检查中，C 与 Wasm 在传入相同文件时全部一致。Windows 系统选字与指定文件的 Wasm 有 12 帧不同，均请求了 `Segoe UI Variable`。将本机 GDI 实际选中的主文件和家族传给 Wasm 后，这 12 帧与主线和 libass-vmod 的系统选字结果一致。不同的机器、字形、字重和排版方式仍要单独核对。实际选字不一定能从 ASS 的家族名推断。

**投影、遮罩和运动模糊。** 一次跟踪中，同一角度的余弦分别为 `0.98908113037461864` 和 `0.98908113037461876`。插值后遮罩覆盖率分别落在 1 之前的一个浮点数和 1。通道截断会放大这个差别。先核对 `WasmLens.h` 的三角函数、`MatteDepth.cpp` 的畸变计算和 `Rasterizer.cpp` 的光圈缩放。检查密集粒子时还要核对 `gpu/exposure.glsl` 与 `ParticleExposure` 的乘法顺序。两者先取采样步数的双精度倒数，再乘采样位置。直接相除会在部分三步快门的最后一次采样改变覆盖率的舍入。

出现字幕消失、整层位移、背景读错、跳转后画面改变或 GPU 改变像素时，应单独排查。

## 先找出从哪一步开始不同

源码路径相对于 `source.zip` 的根目录。先固定输入视频帧、像素格式、有效画面、字幕源文件、附件、解码方式、实际播放时间和帧率。

| 顺序 | 先比较什么 | 源码入口或验证工具 |
| --- | --- | --- |
| 1 | 播放器使用的 PTS、轨道事件数、字幕包清理和警告 | `src/libass-vmod/web/player.mjs` 的 `watchVideo`、`csri.cpp`、`vmod.cpp`。CSRI 和播放器将秒数舍入到最接近的 100 ns，再传给以毫秒为单位的 API |
| 2 | 标签名、参数、动画和自定义公式 | `src/subtitles/TagTable.h` 与 `RTS.cpp` 的 `SplitSSATags`、`ParseSSATag`、`ParseMadeTag`、`CurveOf`。图层预设另查 `LayerPresets.h` |
| 3 | 实际字体文件、集合索引、字形编号、字重、步进、上升与下降量 | `RTS.cpp` 的 `CText::CText`、`CText::CreatePath`，以及 `src/libass-vmod/AssText.cpp` 的 `Shape` 和 `ass_shape.c` 的 `choose_families`、`vmod_shape` |
| 4 | 变换前的轮廓点、首笔位置、旋转中心、首次预绘和阴影位置 | `RTS.cpp` 的 `CWord::Paint`、`FrameDraw::Draw`、`PaintNoted` 和 `DrawLine`。纯矢量对照能排除排字影响 |
| 5 | 相机、分组、隐藏层的绘制顺序和遮罩边缘 | `RTS.cpp` 的 `RenderFrame`、`SortCards`、`HiddenGroupsFirst`，`MatteDepth.cpp` 的 `CardPlane::Ray` 和 `Place` |
| 6 | 运动采样数、快门累积、景深和模糊的中间结果 | `Rasterizer.cpp` 的 `MotionPlan`、`SpreadPlane`、`Iris` 和 `LensBlur`。在同一入口先关 GPU 再开，核实执行和回退次数 |
| 7 | 输出边界、透明度、视频采样标记、主线程与 Worker 的同一帧 | `vmod_render`、`vmod_render_region`、`web/worker.mjs` 和 `web/render-worker.mjs`。视频比较用不透明 RGBA，CSRI 完整字节另计 |

在 Git 工作树中，可对实际拉取的提交运行下列命令。工具会比较标签表、预设分派和解析段源码，为每个启用标签列出原版行号、本地行号和测试参数。当前基准为 134 个标签、6 个预设入口、2,436 行相同的解析代码。默认要求预设源码也一致。`--preset-reciprocal` 只允许并报告颜色换算中两处显式乘以 `1.f / 255` 的改动，其余差异仍然会报错。这个检查不包含后续字形和效果绘制。

```sh
python src/libass-vmod/tests/tag_map.py 490ea8cb6e817417f3bc624d6526b0d2aa94b366 --preset-reciprocal --output tag-map.md
```

## 如何复测混合特效

以下命令从源码根目录执行。将路径换成对应的原版 DLL、本地插件、独立 DLL 和 Web SDK 的 `web` 目录。需要 Python、NumPy、Node、本机 Arial 系列和宋体。没有 Vulkan 时可以省略 `--vulkan`，报告中将没有原生 GPU 对照。

```sh
python src/libass-vmod/tests/mixed.py build-native/libass-vmod.dll --upstream original/VSFilterMod.dll --web dist/web --controls --seed 613207 --cases 128 --current-formulas --vulkan --exact --report mixed.json
python src/libass-vmod/tests/mixed.py build-native/libass-vmod.dll --upstream original/VSFilterMod.dll --web dist/web --controls --cards --seed 132771 --cases 36 --current-formulas --vulkan --exact --report mixed-current.json
python src/libass-vmod/tests/particles.py build-native/libass-vmod.dll --upstream original/VSFilterMod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --web dist/web --report particles.json
```

`mixed.py` 使用原仓 `tests/check_random.py` 的渐变背景、脚本生成器和七次采样顺序。四种模式分别覆盖混合特效、遮罩、镜头和光圈。`--controls` 另测把文字及其行内格式换成矢量路径的脚本。两组都计入总数，空白和重复时间点保留。`--cards` 按每种镜头模型各加一组动态遮罩，涵盖相机运动、畸变和视场角变化。下表每列使用同一批脚本。CSRI 比较每个字节，Wasm 比较视频上的不透明 RGBA。

| 脚本组 | 主线与独立 CSRI | 原生 C 与 Node/Wasm | 原生 CPU 与 Vulkan |
| --- | ---: | ---: | ---: |
| 单线程，种子 613207，128 条 × 8 组 | 7,168 / 7,168 | 7,168 / 7,168 | 7,168 / 7,168 |
| 单线程，种子 132771，36 条 × 13 组 | 3,276 / 3,276 | 3,276 / 3,276 | 3,276 / 3,276 |
| 多线程，种子 1200991，64 条 × 13 组 | 5,824 / 5,824 | 5,824 / 5,824 | 5,824 / 5,824 |

最后一组使用多线程 Web 构建，在第二条命令中将种子和数量换成 `--seed 1200991 --cases 64`，并更换 Web 目录及报告路径。三组都带 `--current-formulas`。原生成器的两条公式包含未知变量 `a` 和 `bw`。此选项按 `docs/made-tags.md` 将 `bx/bw, by/bh` 改为 `bx/w, by/h`，将 `a*.5` 改为 `body(x,y)*.5`。两端使用相同输入并要求无警告。

- `gdi` 比较原版与系统选字的独立 CSRI 全部字节，`visible` 只比较可见颜色。`files` 比较独立库系统选字与指定文件。`filesVsGdi` 和 `webVsGdi` 分别比较指定文件的原生 C、Wasm 与原版可见颜色。
- `web` 比较指定文件的原生 C 与 Wasm，`gpu` 比较原生 CPU 与 Vulkan。差异项包含像素数量、峰值、首个不同位置和两侧颜色。
- `--survey` 保留 Web 的逐像素差异，仍检查重复时间、读取背景的标志、警告、GPU 结果和回退。去掉该选项后，单个像素差异也会失败。`--exact` 还要求与原版以及系统选字相同。
- 重现某一脚本时，可指定 `--first 12 --cases 1 --seed 132771`，保留其他输入选项。单个脚本可能没有支持的 GPU 任务。浏览器回放用 `browser.py --mixed mixed-current.json`，加上 `--upstream` 与两个位置参数。浏览器按同一个 Wasm 模块在 Node 生成的帧哈希检查，原生差异留在原报告。
- `particles.py` 在 127、128、511、512 个矢量图形处各测普通绘制和运动模糊，覆盖 Windows 批处理分支的切换位置。每组 5 次采样，第一次与最后一次时间相同。

上述检查覆盖固定输入和本机环境。不能将一致比例外推为任意字幕的正确率。
