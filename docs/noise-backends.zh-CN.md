# 噪声计算后端试用说明

[English](noise-backends.md)

Windows x64。安装配套计算程序后默认按需自动选择，单独安装 DLL 时使用 CPU。开启显卡后仍由 CPU 完成解析、排版、字形光栅化、遮罩和最终混合。只把符合条件的噪声填充交给独立计算程序。不要求每个安装了 DLL 的机器都有 Vulkan。

## 试用

本版在 `VSFILTERMOD_NOISE_BACKEND` 为空或未设置时读取 `VSFILTERMOD_GPU_BACKEND`。非空的单项设置优先，包括 `cpu`。全局 `auto` 可以同时开启本后端和[矢量粒子后端](particle-backends.zh-CN.md)。下面的处理范围和数据说明只适用于噪声。

使用含计算后端的 x64 版。把 `VSFilterMod.Noise.exe` 和 `VSFilterMod.dll` 放在同一目录。程序只从已加载 DLL 所在目录找计算程序，不从字幕目录搜索。请保留同一套源码构建出来的文件。32 位 DLL 和早期未包含后端的版本不会启动它。

如需诊断，可在新的 PowerShell 窗口中设变量，再从这个窗口启动测试程序或宿主。作用范围是当前进程及其子进程。关闭窗口即可结束这一组配置。已经运行的播放器需要重新启动。

```powershell
$env:VSFILTERMOD_NOISE_BACKEND = 'auto'
$env:VSFILTERMOD_NOISE_TRACE = '1'
& '.\VSFilterMod.Noise.exe' --probe
```

上面的命令在计算程序目录运行。`--probe` 独立检查能否创建设备和编译着色器，不代表实际渲染时一定选中 GPU。随后从同一窗口打开宿主，用仓库的 `docs/samples/banner.ass` 或下面的例子试用。在 1920×1080 的脚本里设置靠左上对齐、零描边、零阴影。

```ass
{\an7\pos(0,0)\bord0\shad0\1noise(900,.12,1,4,.35,1.25,1,0,0,100,0,&HFF5A2E&,&HF65C8B&,&HE04CC8&,&H9D4DFF&,&H3D8AFF&)\p1}m 0 0 l 1920 0 1920 1080 0 1080
```

| VSFILTERMOD_NOISE_BACKEND | 行为 |
|---|---|
| `cpu` 或不认识的值 | 仅 CPU，不拉起计算程序 |
| `auto` 或两项均未设或为空 | 比较 CPU、可用的 Vulkan 和 OpenGL，包含传输和回读，按实际结果选择 |
| `vulkan` 或 `opengl` | 只试该接口。仍要求参数合适、设备可用、初次像素校验通过。允许比 CPU 慢，适合排查 |

`VSFILTERMOD_NOISE_TRACE=1` 会在标准错误和 Windows 调试输出写诊断。0 表示 CPU，1 表示 Vulkan，2 表示 OpenGL，3 表示两种设备候选。`launch` 和 `ready` 是启动状态，`verified` 是对照校验，`selected` 是后续选择，`slow` 和 `recheck` 表示耗时变化触发重新评估。`unavailable`、`mismatch`、`error` 或 `fallback` 表示设备或计算程序不可用，或校验失败。日志中有些行没有完整的计时，0 未必代表实际耗时为零。

日志中的 `direct` 表示 Vulkan 已导入回读用的共享内存。可设 `VSFILTERMOD_GPU_STAGING=1` 强制中转。`render` 表示本次采用设备计算的颜色，`render-probe` 同时做了 CPU 对照，`render-split` 表示同帧分区。旧计算程序沿用原有的回读位置，新版会协商对齐回读。

**可选的同帧分区** 需要另设 `$env:VSFILTERMOD_NOISE_SPLIT = '1'` 并使用 `auto`。适用于至少 524,288 像素、高度至少 96 的区域。先分别校验设备，实测时间接近时才尝试分区。显卡算上方连续行，CPU 算余下行，共用原有坐标。分界按两边每行耗时调整，连续三次没能超过单设备历史成绩会停用这次分区。`split` 和 `solo` 可查切换。此模式会占用更多 CPU，实时解码吃紧时留空。

## 何时会启用

- 先满足 CPU 的 AVX2 条件。只试非透视、无额外颜色包装、宽度至少 96、该段没有被卡拉 OK 分界跨过的字面填充。`scale` 换算到画面后至少 40，`screen` 为 0 或 1，`type` 为 0 或 1，1 到 6 个倍频，2 至 8 个色标。过大或非有限的坐标参数会跳过计算设备。符合条件的静态图案可以直接复用颜色。
- 计算区至少 131,072 像素、至多 4096 × 2304 个像素，单轴上限 8192。32 × 16 采样点中至少 192 个有覆盖。小字、稀疏字、条带、透视映射和其他不支持的组合继续走 CPU。
- 着色器使用双精度。Vulkan 需要 1.1 以上和 shaderFloat64，OpenGL 使用 GLSL 4.30 计算着色器。初始化期间继续在 CPU 绘制。对面积、扭曲开关与倍频分组，每组每种候选先测两次，逐一比对有覆盖的 ARGB 结果。`auto` 的单设备路径要求 GPU 最佳值比 CPU 最佳值快超过 10%。校验只覆盖实测帧，不能证明所有驱动与参数下均等价。
- GPU 连续三次显著慢于基准会被排除。持续变慢的 CPU 也能触发重测，留有冷却期。驱动安装状况、时钟、其他并行任务都可能改变选择。当前只在两个接口与 CPU 之间选择。
- 主程序以受限继承句柄传入事件、父进程同步句柄和共享内存。计算程序只接收数值参数和尺寸，写回颜色。没有传入整帧视频、字体或字幕文本。每实例共享映射约 36 MiB，校验另有参考图和驱动缓冲。初始化最多观察 10 秒，发出请求后的等待上限 500 ms，超时、进程退出、序号不符、设备报错或首轮颜色不符时会放弃相应结果，CPU 继续。最坏情况下仍可见卡顿。
- ASS 没有后端选择权。关闭时设 `$env:VSFILTERMOD_NOISE_BACKEND = 'cpu'` 并重新打开宿主。也可把计算程序移出 DLL 目录。

## 构建与验证

按仓库构建说明先生成 Release (MOD) x64 DLL。在已经设置 `VULKAN_SDK` 的 VS 2022 x64 开发者 PowerShell，从仓库根目录执行。只用 CPU 可以省去计算程序。后端补丁沿用同一个 Windows 解决方案，计算程序另行构建。

```powershell
python -X utf8 tools/noise/build.py
$dir = 'bin\x64\VSFilter\Release (MOD)'
$dll = Join-Path $dir 'VSFilterMod.dll'
& (Join-Path $dir 'VSFilterMod.Noise.exe') --probe
python -X utf8 tests/check_noise_gpu.py $dll --cases 32 --require-device
python -X utf8 tests/check_noise_gpu.py $dll --cases 12 --instances 2 --modes auto
python -X utf8 tests/check_noise_fault.py $dll
python -X utf8 tests/check_noise_split.py $dll --cases 24
```

`--require-device` 用于两种驱动都可用且实测真的走到 GPU 的环境。如果要考察缺设备时的回退，去掉该参数。故障注入会在临时目录里放测试用的计算程序。最后一项需要能触发实际分区的设备。

## 早期版本的本机结果与限制

i5-13400F 和 RTX 5060，Windows 11。早期四种模式合计 1,948 帧与 CPU 一致，两实例并发另测 402 帧。缺计算程序测了 81 帧，退出、超时、错误序号、错误状态、错误像素五种注入各 27 帧，均回到 CPU 并与参考一致。加入 GPU 混合加速后四种模式再测 668 帧。同帧分区另测 241 帧，覆盖奇数宽高与乱序跳转。

含 AVX2 混合的自适应版与早期 AVX2 版交错测，4K 噪声 P50 为 230.65 → 103.23 ms，完整横幅 450.10 → 313.25 ms。这里包含两版 CPU 混合的差异。单独增开同帧分区时，1080p P50 为 15.34 → 11.24 ms，4K 为 82.94 → 82.13 ms，4K 的 P95 略高。建议保持可选，勿据此宣称 4K 全屏特效可实时。机器切换频率对两组测试影响很大，受测显卡仅一款。
