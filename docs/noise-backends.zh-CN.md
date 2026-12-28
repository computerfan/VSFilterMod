# Windows x64 单 DLL 噪声加速

[English](noise-backends.md) · [密集绘图](particle-backends.zh-CN.md)

安装 x64 Release (MOD) 版 `VSFilterMod.dll`，驱动提供兼容接口即可自动尝试加速大面积密集噪声。解析、排版、字形光栅化、遮罩和最终混合仍由 CPU 完成。无需安装额外程序或设置环境变量。字幕无法指定后端或提供着色器。

## 可选诊断

在 PowerShell 中设置 `$env:VSFILTERMOD_NOISE_TRACE = '1'`，从同一窗口启动宿主。可打开 [banner.ass](samples/banner.ass)，也可在 1920 × 1080 的脚本中试用以下绘图。

```ass
{\an7\pos(0,0)\bord0\shad0\1noise(900,.12,1,4,.35,1.25,1,0,0,100,0,&HFF5A2E&,&HF65C8B&,&HE04CC8&,&H9D4DFF&,&H3D8AFF&)\p1}m 0 0 l 1920 0 1920 1080 0 1080
```

| VSFILTERMOD_NOISE_BACKEND | 行为 |
|---|---|
| `cpu` 或不认识的值 | 只用 CPU |
| `auto` 或两项均未设或为空 | 优先尝试 Vulkan，按需准备 OpenGL。与 CPU 对比时计入传输和回读 |
| `vulkan` 或 `opengl` | 只试该接口。仍要求参数合适、设备可用、初次像素校验通过。允许比 CPU 慢，适合排查 |

单项设置未指定或为空时继承 `VSFILTERMOD_GPU_BACKEND`。如需禁用噪声加速，设置 `VSFILTERMOD_NOISE_BACKEND=cpu` 后重启宿主。

`VSFILTERMOD_NOISE_TRACE=1` 会在标准错误和 Windows 调试输出写诊断。0 表示 CPU，1 表示 Vulkan，2 表示 OpenGL，3 表示两种设备候选。`launch` 和 `ready` 是启动状态，`verified` 是对照校验，`selected` 是后续选择，`slow` 和 `recheck` 表示耗时变化触发重新评估。`unavailable`、`mismatch`、`error` 或 `fallback` 表示设备或计算线程不可用，或校验失败。日志中有些行没有完整的计时，0 未必代表实际耗时为零。

日志中的 `probe-gl`、`gl-ready`、`gl-unavailable` 分别表示按需准备 OpenGL、准备成功、准备失败。`direct` 表示 Vulkan 已导入回读用的私有缓冲区。可设 `VSFILTERMOD_GPU_STAGING=1` 强制中转。`render` 表示本次采用设备计算的颜色，`render-probe` 同时做了 CPU 对照，`render-split` 表示同帧分区。

**可选的同帧分区** 需要另设 `$env:VSFILTERMOD_NOISE_SPLIT = '1'` 并使用 `auto`。适用于至少 524,288 像素、高度至少 96 的区域。先分别校验设备，实测时间接近时才尝试分区。显卡算上方连续行，CPU 算余下行，共用原有坐标。分界按两边每行耗时调整，连续三次没能超过单设备历史成绩会停用这次分区。`split` 和 `solo` 可查切换。此模式会占用更多 CPU，实时解码吃紧时留空。

## 何时会启用

- 先满足 CPU 的 AVX2 条件。只试非透视、无额外颜色包装、宽度至少 96、该段没有被卡拉 OK 分界跨过的字面填充。`scale` 换算到画面后至少 40，`screen` 为 0 或 1，`type` 为 0 或 1，1 到 6 个倍频，2 至 8 个色标。过大或非有限的坐标参数会跳过计算设备。符合条件的静态图案可以直接复用颜色。
- 计算区至少 131,072 像素、至多 4096 × 2304 个像素，单轴上限 8192。32 × 16 采样点中至少 192 个有覆盖。小字、稀疏字、条带、透视映射和其他不支持的组合继续走 CPU。
- 自动模式先尝试 Vulkan。初始化失败会立即尝试 OpenGL。若校验通过后 Vulkan 最佳耗时低于 CPU 的一半，省去第二套设备初始化和两次校验。遇到收益较低的负载、Vulkan 结果被拒绝或开启分区时，才在后台准备 OpenGL。此时仍由 CPU 继续绘制。请求超时会停用本次计算会话。
- 着色器使用双精度。Vulkan 需要 1.1 以上和 shaderFloat64，OpenGL 使用 GLSL 4.30 计算着色器。初始化期间继续在 CPU 绘制。对面积、扭曲开关与倍频分组，每组每种候选先测两次，逐一比对有覆盖的 ARGB 结果。若首次并行计时提示需要尝试 OpenGL 或保留 CPU，自动模式会在第二次校验中等 GPU 完成后再运行 CPU 对照，减少资源争用。日志 `isolate` 显示此前的计时，`verified` 记录新样本。`auto` 的单设备路径要求 GPU 最佳值比 CPU 最佳值快超过 10%。校验只覆盖实测帧，不能证明所有驱动与参数下均等价。
- GPU 连续三次显著慢于基准会被排除。持续变慢的 CPU 也能触发重测，留有冷却期。驱动安装状况、时钟、其他并行任务都可能改变选择。当前只在两个接口与 CPU 之间选择。
- 每个活跃噪声实例申请约 36 MiB 的私有缓冲区，另有校验参考图和驱动缓冲。计算线程分别加载系统 Vulkan 和 OpenGL 接口，使用自己的 OpenGL 上下文。
- 初始化最多观察 10 秒，请求发出后单次等待上限为 500 ms。超时、设备报错或颜色校验失败会丢弃相应结果，保留 CPU 绘制。驱动发生致命崩溃仍可能影响宿主，计算线程退出前会保留 DLL 引用和缓冲区。

关闭时会先释放场景资源。仅使用 Vulkan 的会话可以在后台保留一个空闲逻辑设备，最多等待 800 毫秒。新场景复用时会记录 `reuse`，仍需重新校验。OpenGL 上下文不跨场景复用。详见[关闭和资源回收](particle-backends.zh-CN.md#校验回退与资源)。

## 验证

在仓库根目录运行以下命令。无兼容显卡时去掉 `--require-device` 可检查回退。传入 `--reference <CPU DLL>` 可与独立构建的原版比较。

```powershell
$dll = 'bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll'
python -X utf8 tests/check_noise_gpu.py $dll --modes default cpu vulkan opengl --require-device
python -X utf8 tests/check_noise_split.py $dll
```

分区测试需要能触发分区的负载和设备组合。故障注入和宿主测试见[测试说明](../tests/README.md#gpu-comparisons)。
