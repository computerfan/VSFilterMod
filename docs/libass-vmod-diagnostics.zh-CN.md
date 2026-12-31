# libass-vmod 画面差异排查

[English](libass-vmod-diagnostics.md)

> r5.3.1-vmod.1 新增，作者 qwe7989199（[#13](https://github.com/computerfan/VSFilterMod/pull/13)）。

本页说明如何把 [libass-vmod](libass-vmod.zh-CN.md) 的画面与滤镜自己的渲染器对照，以及发现差异后从哪里查起。面向修改源码的人。测试程序的英文说明见 [tests/README.md](../src/libass-vmod/tests/README.md)。

**本页用词：** “参照”指从对照提交构建的 `VSFilterMod.dll`，用它自己的渲染器绘制，字形来自 Windows（GDI）。“插件”指使用 libass-vmod 绘制的 `VSFilterMod.dll`。“独立库”指 `libass-vmod.dll`。

下文结果来自 2026-12-29 的一台 Windows x64 测试机，参照为提交 [490ea8c](https://github.com/computerfan/VSFilterMod/tree/490ea8cb6e817417f3bc624d6526b0d2aa94b366)。字体和系统不同，结果也会不同：在另一台电脑上，多数 `.otf` 字体的字形边缘在两个渲染器中[略有差别](libass-vmod.zh-CN.md#画面有什么不同)。各接口共享一份字幕解析和特效代码。最终像素还取决于实际字形、作业顺序、编译器、数学库和处理器。

## 区分字体选择和数值舍入

**系统选字和字形。** ASS 写的是家族名。同一行里缺少的汉字可能从另一款字体获取。Windows 的 GDI 和 DirectWrite 可以选到不同文件，浏览器只看传入的字体。复现时请同时固定常规、粗体、斜体和缺字回退文件、附件顺序、默认家族，并记录各文件的 SHA-256。字体集合还要看具体子字体。用同一主文件不能证明每个字形都相同。

本机的 924 帧字体检查中，C 与 Wasm 在传入相同文件时全部一致。Windows 系统选字与指定文件的 Wasm 有 12 帧不同，均请求了 `Segoe UI Variable`。将本机 GDI 实际选中的主文件和家族传给 Wasm 后，这 12 帧与参照和 libass-vmod 的系统选字结果一致。不同的机器、字形、字重和排版方式仍要单独核对。实际选字不一定能从 ASS 的家族名推断。

**投影、遮罩和运动模糊。** 一次跟踪中，同一角度的余弦分别为 `0.98908113037461864` 和 `0.98908113037461876`。插值后遮罩覆盖率分别落在 1 之前的一个浮点数和 1。通道截断会放大这个差别。先核对 `WasmLens.h` 的三角函数、`MatteDepth.cpp` 的畸变计算和 `Rasterizer.cpp` 的光圈缩放。检查密集粒子时还要核对 `gpu/exposure.glsl` 与 `ParticleExposure` 的乘法顺序。两者先取采样步数的双精度倒数，再乘采样位置。直接相除会在部分三步快门的最后一次采样改变覆盖率的舍入。

**处理器。** `\distort` 使用处理器自带的 1/x 快速估值（`_mm_rcp_ps`），误差不超过 0.03 %，但不同处理器的结果并不相同。滤镜和独立库使用所在电脑的估值，Wasm 模拟的是下文测试机的估值。在一台使用 AMD 处理器（Zen 4）的电脑上，`parity.py` 和 `timeline.py` 只报告 `\distort` 在独立库与 Wasm 之间有差异：字形边缘的 767 个像素，最多相差 28 级（共 255 级）。两边使用相同的估值时，没有像素不同。

出现字幕消失、整层位移、背景读错、跳转后画面改变或 GPU 改变像素时，应单独排查。唯一的例外是 GPU 整帧绘制时的光：[滤镜](graphics-card.zh-CN.md#使用前须知)中可能相差 1 级（共 255 级），[浏览器](libass-vmod-web.zh-CN.md#整帧绘制)中最多相差 3 级。

## 先找出从哪一步开始不同

源码路径相对于源码根目录。先固定输入视频帧、像素格式、有效画面、字幕源文件、附件、解码方式、实际播放时间和帧率。

| 顺序 | 先比较什么 | 源码入口或验证工具 |
| --- | --- | --- |
| 1 | 播放器使用的 PTS、轨道事件数、字幕包清理和警告 | `src/libass-vmod/web/player.mjs` 的 `watchVideo`、`csri.cpp`、`vmod.cpp`。CSRI 和播放器将秒数舍入到最接近的 100 ns，再传给以毫秒为单位的 API |
| 2 | 标签名、参数、动画和自定义公式 | `src/subtitles/TagTable.h` 与 `RTS.cpp` 的 `SplitSSATags`、`ParseSSATag`、`ParseMadeTag`、`CurveOf`。图层预设另查 `LayerPresets.h` |
| 3 | 实际字体文件、集合索引、字形编号、字重、步进、上升与下降量 | `RTS.cpp` 的 `CText::CText`、`CText::CreatePath`，以及 `src/libass-vmod/AssText.cpp` 的 `Shape` 和 `ass_shape.c` 的 `choose_families`、`vmod_shape` |
| 4 | 变换前的轮廓点、首笔位置、旋转中心、首次预绘和阴影位置 | `RTS.cpp` 的 `CWord::Paint`、`FrameDraw::Draw`、`PaintNoted` 和 `DrawLine`。纯矢量对照能排除排字影响 |
| 5 | 相机、分组、隐藏层的绘制顺序和遮罩边缘 | `RTS.cpp` 的 `RenderFrame`、`SortCards`、`HiddenGroupsFirst`，`MatteDepth.cpp` 的 `CardPlane::Ray` 和 `Place` |
| 6 | 运动采样数、快门累积、景深和模糊的中间结果 | `Rasterizer.cpp` 的 `MotionPlan`、`SpreadPlane`、`Iris` 和 `LensBlur`。在同一入口先关 GPU 再开，核实执行和回退次数 |
| 7 | 输出边界、透明度、视频采样标记、主线程与 Worker 的同一帧 | `vmod_render`、`vmod_render_region`、`web/worker.mjs` 和 `web/render-worker.mjs`。视频比较用不透明 RGBA，CSRI 完整字节另计 |

要确认修改没有影响标签的读取方式，可在 Git 工作树中运行下列命令。工具将标签表、预设和解析段源码与指定的提交比较，有任何不同就会报错。一致时为全部 134 个标签列出参照行号、本地行号和测试参数。这个检查不包含后续字形和效果绘制。

```sh
python src/libass-vmod/tests/tag_map.py origin/master --output tag-map.md
```

## 如何复测混合特效

以下命令从源码根目录执行。将路径换成对应的参照 DLL、本地插件、独立 DLL 和 Web SDK 的 `web` 目录。需要 Python、NumPy、Node、本机 Arial 系列和宋体。没有 Vulkan 时可以省略 `--vulkan`，报告中将没有原生 GPU 对照。

```sh
python src/libass-vmod/tests/mixed.py build-native/libass-vmod.dll --upstream original/VSFilterMod.dll --web dist/web --controls --seed 613207 --cases 128 --current-formulas --vulkan --exact --report mixed.json
python src/libass-vmod/tests/mixed.py build-native/libass-vmod.dll --upstream original/VSFilterMod.dll --web dist/web --controls --cards --seed 132771 --cases 36 --current-formulas --vulkan --exact --report mixed-current.json
python src/libass-vmod/tests/particles.py build-native/libass-vmod.dll --upstream original/VSFilterMod.dll --plugin "bin/x64/VSFilter/Release (MOD)/VSFilterMod.dll" --web dist/web --report particles.json
```

`mixed.py` 使用原仓 `tests/check_random.py` 的渐变背景、脚本生成器和七次采样顺序。四种模式分别覆盖混合特效、遮罩、镜头和光圈。`--controls` 另测把文字及其行内格式换成矢量路径的脚本。两组都计入总数，空白和重复时间点保留。`--cards` 按每种镜头模型各加一组动态遮罩，涵盖相机运动、畸变和视场角变化。下表每列使用同一批脚本。CSRI 比较每个字节，Wasm 比较视频上的不透明 RGBA。

| 脚本组 | 参照与独立库 CSRI | 原生 C 与 Node/Wasm | 原生 CPU 与 Vulkan |
| --- | ---: | ---: | ---: |
| 单线程，种子 613207，128 条 × 8 组 | 7,168 / 7,168 | 7,168 / 7,168 | 7,168 / 7,168 |
| 单线程，种子 132771，36 条 × 13 组 | 3,276 / 3,276 | 3,276 / 3,276 | 3,276 / 3,276 |
| 多线程，种子 1200991，64 条 × 13 组 | 5,824 / 5,824 | 5,824 / 5,824 | 5,824 / 5,824 |

最后一组使用多线程 Web 构建，在第二条命令中将种子和数量换成 `--seed 1200991 --cases 64`，并更换 Web 目录及报告路径。三组都带 `--current-formulas`。原生成器的两条公式包含未知变量 `a` 和 `bw`。此选项按 `docs/made-tags.md` 将 `bx/bw, by/bh` 改为 `bx/w, by/h`，将 `a*.5` 改为 `body(x,y)*.5`。两端使用相同输入并要求无警告。

- `gdi` 比较参照与系统选字的独立 CSRI 全部字节，`visible` 只比较可见颜色。`files` 比较独立库系统选字与指定文件。`filesVsGdi` 和 `webVsGdi` 分别比较指定文件的原生 C、Wasm 与参照可见颜色。
- `web` 比较指定文件的原生 C 与 Wasm，`gpu` 比较原生 CPU 与 Vulkan。差异项包含像素数量、峰值、首个不同位置和两侧颜色。
- `--survey` 保留 Web 的逐像素差异，仍检查重复时间、读取背景的标志、警告、GPU 结果和回退。去掉该选项后，单个像素差异也会失败。`--exact` 还要求与参照以及系统选字相同。
- 重现某一脚本时，可指定 `--first 12 --cases 1 --seed 132771`，保留其他输入选项。单个脚本可能没有支持的 GPU 任务。浏览器回放用 `browser.py --mixed mixed-current.json`，加上 `--upstream` 与两个位置参数。浏览器按同一个 Wasm 模块在 Node 生成的帧哈希检查，原生差异留在原报告。
- `particles.py` 在 127、128、511、512 个矢量图形处各测普通绘制和运动模糊，覆盖 Windows 批处理分支的切换位置。每组 5 次采样，第一次与最后一次时间相同。

上述检查覆盖固定输入和本机环境。不能将一致比例外推为任意字幕的正确率。

## 固定标签、时间轴和完整场景

在 Windows 上，`parity.py --exact --web` 可同时检查参照、插件、独立库和 Node 中的 Wasm。给 `browser.py` 加上 `--upstream` 可以用同一个参照 DLL 检查浏览器主线程和 Worker。具体命令见[测试说明](../src/libass-vmod/tests/README.md#all-in-one-go)。

每个启用的标签取一组样例，比较 640 × 270 画面在 2200 毫秒时的结果。测试使用本机 Arial 和 Times New Roman，分发包不含这些字体。网页视频输出按不透明 RGBA 对照。其他字号、旋转角度、缺字回退和合成字重仍可能影响画面。复现某段字幕时，建议同时提供常规、粗体和斜体的原始字体文件。

### 时间轴和跳转

`timeline.py` 在每组字幕上连续采样 19 次，包含起止边界、非整数毫秒、重复时间点和倒序跳转。滤镜将秒数舍入到最接近的 100 纳秒，测试会将相同时间点传给以毫秒为单位的 Web API。`browser.py --timeline` 用同一组输入复测主线程和 Worker。

在本机 134 个样例共采样 2,546 次，含 421 次空白画面和 274 种不同的 RGBA 帧哈希。两种 libass-vmod CSRI 入口均与参照逐字节一致。Node/Wasm 与独立库的可见像素也全部一致。

### 文档中的示例脚本

`samples.py` 按原始内容回放 `docs/samples` 下的全部 ASS（测试当天为 11 份），包括运动示例、玻璃、灯光、景深、烟雾和粒子程序。每份字幕连续采样 10 次，含两次回看。`browser.py --samples` 可用相同的脚本、时间点和字体文件回放。

本机 512 × 288 的 110 次采样全部通过 `--exact`。Windows 插件和独立库的 CSRI 与参照逐字节一致。指定同一批字体的 C 与 Wasm 输出一致，原生 CPU 与 Vulkan 输出也一致。

额外的 `--controls` 测试保留 `sand.ass` 和 `splash.ass` 的粒子程序与时间轴，只把文字换成相同的矢量轮廓，20 次采样与参照全部一致。`sand.ass` 根据字形覆盖率生成初始粒子，字形的细微差异可能影响之后的粒子分布。矢量对照单独统计。

## 字体调查

Windows 未提供字体附件且未设默认家族时，如果 GDI 没有请求的字体，libass-vmod 会改用 GDI 选出的替代家族。只有 DirectWrite 认识的名称也算作没有，例如每个字重各自成为一个 GDI 家族的 `Noto Sans CJK SC`。浏览器不读取系统字体。要在两端复现同一次选字，应传入相同的字体文件并指定默认家族。匹配的字体缺少某个字符时仍可能显示缺字符号。

以下为 2026-12-29 在 Windows x64 上以提交 `490ea8c` 为参照的结果。每帧 640 × 270，在 2200 毫秒时渲染。CSRI 比较包括反向覆盖率，网页视频比较使用不透明 RGBA。字体调查独立于标签样例。

| 对照范围 | 完全一致的帧 |
| --- | ---: |
| 参照与 libass-vmod 的固定标签样例 | 134 / 134 |
| 65 个字体家族，Windows 插件与独立库的 CSRI | 924 / 924 |
| 传入相同字体文件，原生 C API 与 Node 中的 Wasm | 924 / 924 |
| Windows 系统选字的 CSRI 与指定文件的 Wasm | 912 / 924 |
| Windows 系统选字的 CSRI 与按参照的主字体重测的 Wasm | 924 / 924 |
| 参照与指定文件的 Wasm | 912 / 924 |
| 参照与按参照的主字体重测的 Wasm | 924 / 924 |
| 参照与 libass-vmod 的 CSRI | 924 / 924 |

**已知选字差异**　有 12 帧请求了 `Segoe UI Variable`。本机 GDI 将该家族名映射为宋体 `simsun.ttc`，原先给 Web 指定的文件为 `SegUIVar.ttf`。保持 ASS 不变，用 GDI 选中的文件和家族重测这 12 帧，12 帧均与参照完全一致。两组输入的结果都保留。

系统选字时，参照、Windows 插件和独立库在 924 帧中均逐字节一致。此结果限于所测字体、字重、语言、分辨率和排版。

两组保留用例 `holdout` 和 `holdout-variable` 共 204 帧，`scripts` 有 240 帧，`postscript` 有 54 帧，全部与参照一致。这些样例已用于调试。最后一组覆盖静态 CFF1 轮廓和生成的笔画微调样例。动态切换提示掩码或使用不支持的变换时，仍可能按未微调的轮廓绘制。

`typography.py` 默认运行 630 帧。指定 `--group scripts --group postscript` 单独运行另外 294 帧。`--strict-files` 检查相同文件的原生和 Wasm 输出，`--strict-web` 还检查系统选字，后者在本机有上述 12 项失败。`--audit-fonts` 按参照参数查询 GDI 的主字体，校验整个字体文件的 SHA-256，再单独传入该文件和家族名复测 C 与 Wasm。此方法不能确定逐字符回退、集合中的每个子字体或可变轴。程序会列出缺失的字体，不下载或分发系统字体。

`gallery.py` 使用字体报告和可选的固定标签报告生成离线对照页。工具会核验字体与帧哈希，重新渲染参照、独立库和 Node 中的 Wasm。使用 `--audit-fonts` 生成的报告可以在同一帧切换系统选字、指定文件和参照选字。页面支持按文件、字体、文字和差异像素数筛选，点击画面可放大。字体和标签分开统计。命令见[测试说明](../src/libass-vmod/tests/README.md#the-survey-of-fonts)。

## 标签组合与随机脚本（Windows）

在源码根目录中，用 64 位 Python 3.10 或更新版本及 NumPy 复测。从同一个对照提交构建两份参照 DLL。纯 CPU 版用 `/p:VSFMEnableGPU=false`，另一份用默认的 x64 构建。以下示例假设它们分别在 `mainline\cpu-x64\VSFilterMod.dll` 和 `mainline\x64\VSFilterMod.dll`，待测版在 `sdk\bin\libass-vmod.dll`。每次测量使用新的输出文件名。

```bat
python src\libass-vmod\tests\compare_win64.py --set tags --mainline mainline --sdk sdk\bin\libass-vmod.dll --mode off --engines cpu sdk --high-qos --rounds 7 --positive --check-effect --out cpu.jsonl
python src\libass-vmod\tests\compare_win64.py --set tags --mainline mainline --sdk sdk\bin\libass-vmod.dll --mode auto --engines auto sdk --high-qos --rounds 7 --positive --check-effect --out auto.jsonl
python src\libass-vmod\tests\summarize_win64.py cpu.jsonl auto.jsonl --output results --limit 1.10 --strict
```

每个标签在同一幅 1920 × 1080 的 BGRx 画面上预热 6 帧，再按 30 fps 取 36 帧。两份 DLL 的调用顺序轮换，只计 `csri_render`。每轮先求有效帧平均耗时，再取多轮中位数。`results\tags.csv` 列出各标签两种模式的耗时和像素差异。`--strict` 会在任何一项的未取整耗时比超过 1.10 时返回非零。计时与画面分别检查。移除标签的效果对照在计时之外执行，`\hdr` 另用 C 接口开启 HDR 核对。

滤镜默认关闭 GPU。自动组在测试进程内设置 `VSFILTERMOD_GPU_BACKEND=auto` 和 `LIBASS_VMOD_GPU=auto`，不修改播放器设置。自动模式允许回退到 CPU。需要确认粒子和噪声实际提交时，另开进程加 `--trace`，不要把日志轮次计入速度。

下面的测试将每个标签与 14 组效果分别组合，覆盖旋转、动画、卡拉 OK、遮罩、光照、中文、竖排、小字号粗体、逐字装饰线和中西文混排等情况。其中三组会替换为中文文本，因此跳过 Windows-1251 的 `\fe` 用例。默认时间轴包括回退和重复定位。`--controls` 分别在两个渲染器中移除被测标签，检查组合后效果是否仍然可见。`--replay` 只重跑出现差异的场景，保留原时间轴和分辨率。每帧的 `delta` 依次记录四通道不一致像素数、RGB 不一致像素数、最大 RGB 误差和第 4 字节最大误差。

```bat
python src\libass-vmod\tests\combined_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --controls --out mix.jsonl
python src\libass-vmod\tests\combined_win64.py --mainline mainline --sdk sdk\bin\libass-vmod.dll --controls --replay mix.jsonl --out retry.jsonl
```

给 `combined_win64.py` 加上 `--themes projection` 可单测关闭辉光后的光束。以下 1080p 计时包含全部 15 组效果，还为长行移出画面的四组 `\q` 增加短行对照。汇总检查全部 2,011 项的像素。如果参照在有效计时帧中始终没有可见输出，该项只比较像素，不判速度。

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

## 网页端速度

### 与 JASSUB 比较常规 ASS

源码中的 `src/libass-vmod/tests/compare_web.py` 在同一浏览器中交替调用 JASSUB 和 libass-vmod，使用同一个字体文件、脚本、时钟和分辨率。准备好 Python Playwright、Chromium Headless Shell、esbuild 和 JASSUB 2.5.40 后，在源码根目录运行以下示例。第一个参数是构建目录。

```sh
python src/libass-vmod/tests/compare_web.py build-parallel --jassub node_modules/jassub --font C:/Windows/Fonts/arial.ttf --width 1920 --isolated --offscreen --accelerated --rounds 7 --frames 84 --report common.json
python src/libass-vmod/tests/compare_web.py build-parallel --jassub node_modules/jassub --language zh --font C:/Windows/Fonts/simhei.ttf --width 1920 --isolated --offscreen --accelerated --rounds 7 --frames 84 --report common-zh.json
```

两条命令使用跨源隔离和多线程构建，交给 Worker 直接呈现。计时从发出请求到画布提交，包含线程通信。每轮预热 10 帧，再计时 84 帧。分别取 7 轮平均耗时的中位数，再相除。加 `--profile` 可单独分析 Worker 内部和消息往返。报告保留首帧、逐帧样本、P95、超出 30 或 60 fps 帧预算的次数、画面覆盖和字体指纹。两种排版引擎的轮廓可能不同。VSFilterMod 扩展和完整播放应当单独测量。

### 复测整段播放

从源码根目录执行下面的命令，使用 Playwright 的 Chromium Headless Shell。示例直接传入 Georgia 粗体文件，无需授权访问系统字体库。替换字幕和资源路径即可测试其他脚本。

```powershell
python -m playwright install chromium --only-shell
python src/libass-vmod/tests/preview.py bin/libass-vmod-web/libass-vmod.html docs/samples/sand.ass C:/Windows/Fonts/georgiab.ttf --modes auto webgpu auto --report playback.json
```

每轮从头播放到结尾，使用内置 960 × 540 背景，核对每个 30 fps 时间点。报告中的 `fps` 按首末两次画布提交间隔计算，`workerMs` 包含任务往返，`gpuPasses` 是实际 GPU 遍数。单帧耗时的倒数无法反映等待刷新、合成和偶发长帧的影响。连接真实视频后的帧率还受视频尺寸、解码和媒体时钟影响。
