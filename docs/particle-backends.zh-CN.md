# 密集矢量粒子的 Vulkan 后端

[English](particle-backends.md) · [噪声后端](noise-backends.zh-CN.md) · [对照测试](../tests/README.md#gpu-comparisons)

这个实验功能只在 Windows x64 的 Release (MOD) 版中提供。默认自动选择。安装配套计算程序后才按需检测对应功能，单独安装 DLL 时使用 CPU。无需设置环境变量。未设置分项覆盖时，可在启动宿主前设置 VSFILTERMOD_GPU_BACKEND=cpu 禁用加速。现有 ASS 脚本无须改动，也没有能在字幕里启动程序的标签。

## 试用

将同一版的 `VSFilterMod.Particles.exe` 和 `VSFilterMod.dll` 放在同一个可信目录。要试大面积噪声，再放入同一版的 `VSFilterMod.Noise.exe`。如需诊断，可在这个目录中打开 PowerShell，执行以下命令，再从这个窗口启动使用这份 DLL 的宿主。

```powershell
& '.\VSFilterMod.Particles.exe' --probe
$env:VSFILTERMOD_GPU_BACKEND = 'auto'
$env:VSFILTERMOD_PARTICLE_TRACE = '1'
```

探测只检查设备和着色器。已经运行的宿主需要完全退出再启动。关闭这个窗口后，新开的窗口不会继承这些设置。Win32 仍走 CPU。只有 DLL 也可以正常使用。

| 变量 | 作用 |
|---|---|
| `VSFILTERMOD_GPU_BACKEND` | 全局默认值。`cpu`、`auto` 或 `vulkan`。未设或为空时为 auto |
| `VSFILTERMOD_PARTICLE_BACKEND` | 粒子单独选择，覆盖全局值。`auto` 比较实耗，`vulkan` 允许较慢的显卡，适合排查。其他非空值走 CPU |
| `VSFILTERMOD_NOISE_BACKEND` | 噪声单独选择，另支持 `opengl`。全局写 `opengl` 时也只有噪声能使用它 |
| `VSFILTERMOD_PARTICLE_TRACE=1` | 向标准错误和 Windows 调试输出写诊断。测速以外的正常使用可以关闭 |
| `VSFILTERMOD_GPU_STAGING=1` | 禁用两种 Vulkan 后端的共享内存直传，强制中转，便于比较驱动差异 |

要确保两种计算都关闭，将三个 BACKEND 变量都设为 `cpu` 后再启动宿主。请勿在渲染中途改变量。每个实例在遇到能加速的工作时读取配置。

## 处理范围

- CPU 负责 ASS 解析、字形、时序、投影、1/8 像素位置的矢量遮罩缓存和有序分块。Vulkan 计算快门曝光和高斯模糊，并按原顺序合成填充、描边和阴影。纯平移的 `\motionblur` 和 `\move` 也能复用 CPU 遮罩，这项改进在关闭 GPU 后仍生效。
- 需要多核、AVX2、32 位绘图表面、Vulkan 1.1 和 `shaderFloat64`。原有动态绘图批处理条件继续生效。不会用 GPU 绘制任意文字、普通图像、场景光照或整段视频。
- 每帧至多选择一个连续区段，优先运动绘图最多的区段。至少连续 4,096 个可批处理的矢量事件。文字和其他事件会截断区段，保持脚本层次。若其中含阴影，每个事件计两个任务。自动模式只试至少 16,384 个运动任务的区段。固定接口也会跳过不支持的组合。
- 画面至多 4096 × 2304，至多 131,072 个任务。运动前的紧凑遮罩至多 16 × 16，处理后按 16、24 或 32 像素行宽，仅保留需要的行。位置相位相同的阴影和主体可共用遮罩，遮罩缓冲上限 128 MiB。纯横向或纵向运动可用解析积分。其他支持的平移、缩放和旋转最多采 8 个时间点。单轴最大采样位移需小于约 3 像素。大图、长拖尾和过密的重叠可能回到 CPU。
- 零星不适合在 GPU 上计算的遮罩可由 CPU 补算，再交给 GPU 按序合成。若超过该段任务数的 1/24、超出大小或缓存限制，该段交给 CPU。少量粒子、不带快门的粒子和短镜头通常直接在 CPU 上更合适。

## 校验、回退与资源

首次启动异步进行，同时由 CPU 正常出图。按是否运动、任务数和画面面积分组。每组最初三次同时计算两份，逐行逐字节比较裁剪区域。切换着色器或曝光算法也会补查。自动模式要求 GPU 最佳耗时比 CPU 最佳耗时少超过 10%，包含任务准备、传输和回读。未达标会冷却 120 次。连续三次超过 CPU 基准的 1.4 倍会暂停 90 次。校验只能覆盖实测帧和设备。

| 日志 | 含义 |
|---|---|
| `launch`、`ready-direct`、`ready-staged` | 启动，已能直传或已能中转 |
| `verified`、`selected`、`cpu` | 对照一致，已选用显卡或暂留 CPU。校验帧仍用 CPU 图 |
| `render` | 这个区段已采用 GPU 回读。`exceptions` 是 CPU 补算的任务数，`localKiB` 是计算程序申请的设备本地缓冲总量，不含驱动等开销 |
| `unsupported`、`slow` | 不支持当前组合或速度过慢 |
| `unavailable`、`fallback`、`allocation`、`mismatch` | 无法启动、请求异常、分配失败或校验不同。放弃设备结果 |

计算程序从 DLL 所在目录启动。只继承共享内存、同步事件和观察父进程的句柄。每个活跃粒子实例的共享映射约 57 MiB。内容包括数字任务、遮罩、分块索引和目标矩形。若底色不均匀，**本地辅助进程会收到该区域已有的画面像素**，范围可能覆盖整幅画面。纯色只传颜色值。没有传入脚本、字体文件或路径，无需网络。支持时导入主机内存，其他设备使用额外中转缓冲。仅回读包围区，起点按 16 像素分块向左上对齐。

启动最多观察 10 秒。发出请求后的一次等待上限为 500 ms。辅助进程退出、序号不符、超时、报错或校验失败时，宿主保留或补画 CPU 结果。异常和首次建缓存仍可能造成卡顿。

## 构建与自测

按[构建说明](building.md)生成 x64 Release (MOD) DLL。在设好 `VULKAN_SDK` 的 VS 2022 x64 开发者 PowerShell 里，从仓库根目录执行。计算程序自带编译好的 SPIR-V，运行时无须安装 SDK。

```powershell
python -X utf8 tools/particles/build.py
$dir = 'bin\x64\VSFilter\Release (MOD)'
$dll = Join-Path $dir 'VSFilterMod.dll'
& (Join-Path $dir 'VSFilterMod.Particles.exe') --probe
python -X utf8 tests/check_particle_gpu.py $dll --global-mode --extra 48 --require-device
python -X utf8 tests/check_particle_gpu.py $dll --instances 2 --cases layer crop spin scale --require-device
python -X utf8 tests/check_particle_fault.py $dll
```

可加 `--reference <CPU 对照 DLL>`。采用含上沿旋转中心和尺寸取整修复的对照版本。故障注入会在临时目录另建模拟程序。仅检查缺设备回退时去掉 `--require-device`。
