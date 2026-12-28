# 密集矢量粒子的 Vulkan 后端

[English](particle-backends.md) · [噪声后端](noise-backends.zh-CN.md) · [对照测试](../tests/README.md#gpu-comparisons)

使用 Windows x64 Release (MOD) 版时，按原来的方式安装一个 `VSFilterMod.dll` 即可。着色器已内置，显卡驱动提供所需接口即可按需自动启用。无需安装 SDK 或辅助程序，无需修改字幕和环境变量。插件不会释放或启动额外 EXE。Win32 和便携构建继续使用 CPU。

普通对白通常不会触发 GPU。驱动调用在宿主内的专用线程执行。缺少运行库、初始化失败、校验不通过或请求超时会回退 CPU。**显卡驱动内部的致命崩溃仍可能导致宿主退出。** 未配置单项覆盖时，可在启动宿主前设置 `VSFILTERMOD_GPU_BACKEND=cpu` 关闭显卡加速。

## 配置与诊断

以下 PowerShell 设置仅用于诊断。完全退出已运行的宿主，再从同一窗口启动宿主查看日志。

```powershell
$env:VSFILTERMOD_PARTICLE_TRACE = '1'
$env:VSFILTERMOD_NOISE_TRACE = '1'
```

| 变量 | 作用 |
|---|---|
| `VSFILTERMOD_GPU_BACKEND` | 全局默认值。`cpu`、`auto` 或 `vulkan`。未设或为空时为 auto |
| `VSFILTERMOD_PARTICLE_BACKEND` | 粒子单独选择，覆盖全局值。`auto` 比较实耗，`vulkan` 允许较慢的显卡，适合排查。其他非空值走 CPU |
| `VSFILTERMOD_NOISE_BACKEND` | 噪声单独选择，另支持 `opengl`。全局写 `opengl` 时也只有噪声能使用它 |
| `VSFILTERMOD_PARTICLE_TRACE=1` | 向标准错误和 Windows 调试输出写诊断。测速以外的正常使用可以关闭 |
| `VSFILTERMOD_GPU_STAGING=1` | 禁用两种 Vulkan 后端的主机内存直传，强制中转，便于比较驱动差异 |

要确保两种计算都关闭，将三个 BACKEND 变量都设为 `cpu` 后再启动宿主。请勿在渲染中途改变量。每个实例在遇到能加速的工作时读取配置。

## 处理范围

- CPU 负责 ASS 解析、字形、时序、投影、1/8 像素位置的矢量遮罩缓存和有序分块。Vulkan 计算快门曝光和高斯模糊，并按原顺序合成填充、描边和阴影。纯平移的 `\motionblur` 和 `\move` 也能复用 CPU 遮罩，这项改进在关闭 GPU 后仍生效。
- 需要多核、AVX2、32 位绘图表面、Vulkan 1.1 和 `shaderFloat64`。原有动态绘图批处理条件继续生效。不会用 GPU 绘制任意文字、普通图像、场景光照或整段视频。
- 每帧至多选择一个连续区段，优先运动绘图最多的区段。至少连续 4,096 个可批处理的矢量事件。文字和其他事件会截断区段，保持脚本层次。若其中含阴影，每个事件计两个任务。自动模式只试至少 16,384 个运动任务的区段。固定接口也会跳过不支持的组合。
- 画面至多 4096 × 2304，至多 131,072 个任务。运动前的紧凑遮罩至多 16 × 16，处理后按 16、24 或 32 像素行宽，仅保留需要的行。位置相位相同的阴影和主体可共用遮罩，遮罩缓冲上限 128 MiB。纯横向或纵向运动可用解析积分。其他支持的平移、缩放和旋转最多采 8 个时间点。单轴最大采样位移需小于约 3 像素。大图、长拖尾和过密的重叠可能回到 CPU。
- 零星不适合在 GPU 上计算的遮罩可由 CPU 补算，再交给 GPU 按序合成。若超过该段任务数的 1/24、超出大小或缓存限制，该段交给 CPU。少量粒子、不带快门的粒子和短镜头通常直接在 CPU 上更合适。

## 校验、回退与资源

首次启动异步进行，同时由 CPU 正常出图。按是否运动、任务数和画面面积分组。每组最初三次分别计算 CPU 和 GPU 两份，逐行逐字节比较裁剪区域。首次并行计时未达到加速门槛时，自动模式可在后续校验中等 GPU 完成后再运行 CPU 对照，避免两者争用资源。日志 `isolate` 显示此前的计时，紧随的 `verified` 记录新样本。切换着色器或曝光算法也会补查。自动模式要求 GPU 最佳耗时比 CPU 最佳耗时少超过 10%，包含任务准备、传输和回读。未达标会冷却 120 次。连续三次超过 CPU 基准的 1.4 倍会暂停 90 次。校验只能覆盖实测帧和设备。

已成功采用 GPU 结果后，单次不支持的区段交给 CPU，并保留原有计时和校验记录。下一次符合条件的区段可立即使用 GPU。连续两次不支持，或从未成功出图就遇到不支持的区段，仍会暂停尝试 12 次。

| 日志 | 含义 |
|---|---|
| `launch`、`ready-direct`、`ready-staged` | 启动，已能直传或已能中转 |
| `compile`、`compiled` | 正在后台准备或已准备好新的着色器变体，期间由 CPU 绘制 |
| `verified`、`selected`、`cpu` | 对照一致，已选用显卡或暂留 CPU。校验帧仍用 CPU 图 |
| `render` | 这个区段已采用 GPU 回读。`exceptions` 是 CPU 补算的任务数，`localKiB` 是插件申请的设备本地缓冲总量，不含驱动等开销 |
| `unsupported`、`slow` | 不支持当前组合或速度过慢 |
| `unavailable`、`fallback`、`allocation`、`mismatch` | 无法启动、请求异常、分配失败或校验不同。放弃设备结果 |

根据设备能力选择 Vulkan 适配器，优先尝试符合条件的独显，设备创建失败时可尝试其他显卡。每个活跃绘图实例使用约 57 MiB 的私有主机缓冲区，存放任务、遮罩、分块索引和输出矩形。若底色不均匀，会上传该区域已有的画面像素。纯色只传颜色值。驱动支持时直接导入主机内存，其他情况使用中转缓冲。只回读包围区，起点按 16 像素分块向左上对齐。

初始化和新着色器变体在后台准备，最多观察 10 秒。发出绘制请求后的单次等待上限为 500 ms，超时时可能短暂卡顿。关闭场景不会等待驱动，计算线程退出时才释放自己的缓冲和 DLL 引用。若驱动永久阻塞，资源可能保留至宿主退出。若某条路径的超时请求仍未清理完毕，新场景会暂时跳过该路径。

编辑器连续重开字幕时，可通过日志中的 `reuse` 确认复用了 Vulkan 逻辑设备。关闭时先释放旧场景的缓冲区和管线，再由后台线程最多等 800 毫秒，供同一 DLL、同一特效和相同传输配置的新场景独占接手。每类特效只保留一个空闲设备。新场景重新校验像素和耗时。宿主关闭字幕无需等待这一窗口，DLL 实际卸载会等后台线程退出。若已有两个同类会话关闭后尚在清理驱动资源，新场景也会暂时使用 CPU。

## 构建与验证

按[构建说明](building.md)生成 x64 Release (MOD) 版，工程自动嵌入已提交的着色器。在支持的机器上可从仓库根目录运行以下检查。

```powershell
$dll = 'bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll'
python -X utf8 tests/check_single_dll.py $dll --require-device
python -X utf8 tests/check_particle_gpu.py $dll --mode default --count 25000 --cases plain scale small still --require-device
python -X utf8 tests/check_particle_gpu.py $dll --instances 2 --cases layer crop spin scale --require-device
```

传入 `--reference <CPU DLL>` 可与独立构建的上游逐帧比较。无兼容显卡时去掉 `--require-device`，检查 CPU 回退。故障注入见[测试说明](../tests/README.md#gpu-comparisons)。
