# 用 GPU 绘制

[English](graphics-card.md)

> r5.3.1-vmod.1 新增，粒子和噪声的作者是 qwe7989199（[#11](https://github.com/computerfan/VSFilterMod/pull/11)）。

滤镜平时用 CPU（处理器）画字幕。有三类很重的工作，64 位滤镜可以交给 GPU（显卡）：由几千行字幕组成的粒子、大面积的噪声图案，以及玻璃。画面逐字节相同，只有耗时不同。

默认**关闭**，需要自己打开。其余内容始终由 CPU 绘制，包括文字、边框、`\bloom`、`\rays`、`\3d` 卡片及其光照和镜头虚化。这个设置对滤镜自己的渲染器和 [libass-vmod](libass-vmod.zh-CN.md) 都有效，普通 [libass](install.md#libass) 不使用 GPU。

## 适合我吗

| 脚本里有 | GPU 有没有用 |
|---|---|
| 普通对白、卡拉 OK、屏幕字 | 没有。完全不会用到 GPU |
| 画面上同时有 16,384 个以上连续的小型移动绘图，并带 [`\motionblur`](tags.md#flat-line-motion-blur)。带阴影时只需一半 | 有 |
| 大面积的 [`\$noise`](tags.md#moving-pattern-noise)，约为全高清画面的四分之一以上 | 多数情况下有 |
| 用了 [`\glass`](tags.md#glass-glass) 的整行文字，或很大的玻璃字 | 有。带 `\rays` 的字等情况[收益较小](#gpu-画哪些内容) |
| 同样的粒子，但没有 `\motionblur` | 没有。来回传输比 CPU 直接画更慢 |

逐帧绘制的场合收益最大，例如 Aegisub，以及用 AviSynth 或 VapourSynth 压制。使用 [madVR](install.md#mpc-be-and-other-directshow-players) 的播放器也是逐帧绘制。其他播放器会用多个线程同时画好几帧，其中只有一个线程能用 GPU，收益很小。

1920 × 1080 逐帧绘制，24 线程 CPU 加 GeForce RTX 5070：

| | CPU | 使用 GPU |
|---|---|---|
| 24,000 个带 `\motionblur` 和阴影的粒子 | 17 毫秒 | 12 毫秒 |
| 50,000 个 | 24 毫秒 | 15 毫秒 |
| 铺满画面的噪声，4 个八度 | 15 毫秒 | 15 毫秒 |
| 同上，6 个八度 | 22 毫秒 | 16 毫秒 |
| 20 个玻璃字，每字一行 | 3 毫秒 | 0.6 毫秒 |
| 40 个，在有两盏灯的卡片上 | 10 毫秒 | 2.6 毫秒 |
| 同样的卡片上一个 `\fs420` 的玻璃单词 | 13 毫秒 | 9 毫秒 |

CPU 相对 GPU 越慢，收益越大。

GPU 还能减轻 CPU 的负担。同一台电脑，MPC-BE 加 madVR：6 个八度的噪声占用 17 个 CPU 核心，使用 GPU 后为 1 个；24,000 个粒子占用 6 个，使用 GPU 后为 2 个。

## 打开方法

**播放器：** 勾选 *Use the GPU where it is faster*（在更快时使用 GPU）。它在滤镜设置的 *Misc* 页，也在时钟旁滤镜图标的右键菜单里。立即生效，无需重新打开视频，之后打开的视频也同样有效。

![Misc 页的下半部分，最后一项 Use the GPU where it is faster 已勾选，旁边是 GPU 列表](img/gpu-setting.png)

**Aegisub** 没有这样的菜单，但遵循同一个设置。可以在播放器里勾选，或在命令提示符中把 `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod\General` 下的 DWORD 值 `GPU` 设为 1：

```cmd
reg add HKCU\Software\Gabest\VSFilterMod\General /v GPU /t REG_DWORD /d 1 /f
```

然后重新打开脚本；在播放器中则重新打开视频。改为 `/d 0` 即可关闭。

**AviSynth、VapourSynth：** 使用参数 `gpu`。

```
TextSubMod("song.ass", gpu=true)
```

```python
clip = core.vsfm.TextSubMod(clip, file="song.ass", gpu=1)
```

### 有多个 GPU 时

一台电脑可以有两个 GPU，例如很多笔记本电脑既有 CPU 内置的核显，又有独立显卡。滤镜自己会选第一个能胜任的独立显卡，没有独立显卡时才用核显。也可以指定另一个，例如把独立显卡留给 madVR 或游戏。

**播放器：** 在 *Use the GPU where it is faster* 旁边的列表里选择。有两个以上可选时，滤镜图标的菜单里也有同样的列表，名为 *GPU*。*Automatic* 表示由滤镜决定。选择立即生效。

**Aegisub、AviSynth 和 VapourSynth** 打开 GPU 之后，也使用这里选定的 GPU。不用播放器的话，把名称写进 `GPU` 旁边的字符串值 `GPUDevice`：

```cmd
reg add HKCU\Software\Gabest\VSFilterMod\General /v GPUDevice /t REG_SZ /d "NVIDIA GeForce RTX 5070" /f
```

名称为空就是 *Automatic*。写好之后重新打开脚本。

- 列表里是能胜任这些工作的 GPU。没有列出的不满足[下面的要求](#需要什么)。
- 两个 GPU 同名时，第二个的名称后面带有 `#2`。
- 选定的 GPU 从电脑上拆掉之后，列表显示 *not found*，由滤镜自己选择，直到它回来。
- 全部工作由一个 GPU 完成，不会分给几个 GPU。
- 用哪个 GPU 画面都一样，最初几帧总会[与 CPU 的结果比较](#使用前须知)。

字幕脚本不能打开 GPU，不能选择 GPU，也不能自带着色器。最接近着色器的是[脚本自带的标签](made-tags.md)：公式逐像素计算，但在 CPU 上运行。

## 需要什么

- 64 位滤镜。32 位滤镜全部由 CPU 绘制：设置页中该选项为灰色，菜单中没有这一项
- GPU 驱动支持 Vulkan 1.1，并且着色器支持 64 位浮点（`shaderFloat64`）。噪声也可以用 OpenGL 4.3。OpenGL 用哪个 GPU 由 Windows 决定，所以指定了 GPU 时，只有恰好是它才会用 OpenGL
- 支持 AVX2 的 CPU

不需要安装别的东西。没有合适的 GPU，或 GPU 出错时，由 CPU 绘制。

## 使用前须知

- **在后台启动。** GPU 准备好之前由 CPU 绘制，大约半秒。
- **先核对再使用。** 每一类工作的最初几帧由两边各画一次并比较，有一个字节不同就不用 GPU。计入来回传输后，还要快 10% 以上才会选用。之后的帧不再比较。
- **占用内存，**上述电脑上每类工作为 130 到 220 MB。无论开了多少窗口、片段或线程，同一时间只有一个脚本使用 GPU，其余由 CPU 绘制。20 秒没有适合 GPU 的工作（有其他脚本在等待时为 3 秒），就会释放设备和内存。
- **驱动崩溃会带走整个程序。** 普通错误可以退回 CPU，驱动崩溃不行。如果打开之后播放器会自行退出，请关闭这项设置。
- **出错之后，**这个脚本不再使用 GPU，直到重新打开脚本。关闭再打开这项设置会重试一次。

## GPU 画哪些内容

**粒子。** 按绘制顺序连续排列的一组绘图。CPU 读取字幕行、计算位置，每种形状只画一次。GPU 沿运动方向曝光（`\motionblur`）、做柔化（`\blur`），再按顺序叠加填充、边框和阴影。（脚本自定义标签里的 [`particles`](made-tags.md#particles-tags-with-a-program) 是另一回事，其程序始终在 CPU 上运行。）

- 一组至少 4,096 个绘图，最多 131,072 个，阴影另算一个。中间夹着别的行就会断开。每帧只取带运动模糊最多的一组。
- 形状最大 16 × 16 像素，相邻采样之间移动不到约 3 像素。少数不符合的由 CPU 补画，超过 1/24 时整组由 CPU 绘制。
- 画面最大 4096 × 2304。

**噪声。** `screen` 为 0 或 1 的平滑图案和脉络图案（`type` 0 和 1）。

- 面积至少 131,072 像素，宽度至少 96，并且大部分被覆盖。
- 噪声尺寸至少为视频的 0.5 像素，1 到 6 个八度，2 到 8 种颜色。条纹图案（type 2）仍由 CPU 绘制。
- 自动模式先试 Vulkan。若不可用、像素不符或初测耗时达到 CPU 的两倍，再试 OpenGL。
- 大面积填充时，自动模式可把不同的行交给 CPU 和独立显卡分担。设置环境变量 `VSFILTERMOD_NOISE_SPLIT=0` 可关闭分担，`1` 允许集成显卡也参与。连续三次比单独绘制慢或持平，就停止这类分担。
- 不含透视，也不含 `\kf` 正在扫过的音节。

**玻璃。** 带 [`\glass`](tags.md#glass-glass) 的行，可以是平面的，也可以在有灯光的 `\3d` 卡片上，在 `\group` 里或 `\mask` 下也行。CPU 生成字形和颜色，GPU 负责把斜边磨圆、折射后面的画面、计算光照。

- 一帧里至少有 32,768 像素的玻璃，小字每个按 6,144 像素计。
- 往返一次 GPU 的时间相当于 CPU 画一个小字，所以玻璃字会先等着，直到有别的行要画在其中某个字的位置上，再一起交给 GPU。
- 脚本可以配合：如果每个字上还有高光，把所有高光放到比玻璃更高的图层。高光若按绘制顺序夹在字与字之间，每个字就要单独往返一次。
- 带 `\rays` 的字也要单独往返，因为它的光线会落在下一个字上。
- 以下情况由 CPU 绘制：有 `\cast` 卡片投下阴影，一张卡片上超过 16 盏灯，或摄像机使用三种鱼眼镜头之一（[`\lens`](tags.md#lenses-lens) 1 到 3）。
- 一行玻璃最多 150 万像素。
- 自动模式先逐字节核对两次。若 GPU 初测用时在 CPU 的 90% 到 140% 之间，利用正常绘制再试至多三次。至少两次用时低于 CPU 的 90%，才继续使用 GPU。

环境变量、诊断输出和选择规则的细节见[英文页](graphics-card.md#looking-closer)。
