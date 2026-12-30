# libass-vmod

[English](libass-vmod.md)

> r5.3.1-vmod.1 新增，作者 qwe7989199（[#13](https://github.com/computerfan/VSFilterMod/pull/13)）。

字幕渲染器要做两件事：找到字体并生成字形，再画出文字和特效。VSFilterMod 把第一件事交给 Windows。libass-vmod 改用 libass、HarfBuzz 和 FreeType 生成字形（mpv 和 VLC 也用它们），特效仍由本滤镜绘制。因此它支持全部[标签](tags.md)、[脚本自带的标签](made-tags.md)和[压缩对白](packed-lines.md)。

字形不依赖 Windows，所以同一个渲染器也能用在别处：

| 用途 | 页面 |
|---|---|
| 在 Aegisub、播放器、AviSynth 或 VapourSynth 中使用 | 本页。它已包含在 `VSFilterMod.dll` 中，无需另外安装 |
| 在网页上显示带这些特效的字幕 | [网页播放器](libass-vmod-web.zh-CN.md) |
| 编入播放器或其他程序 | [独立库](libass-vmod-library.zh-CN.md) |

[发布包](https://github.com/computerfan/VSFilterMod/releases)只有滤镜本身，网页播放器和独立库需要从源码构建。

## 一个 DLL，三个渲染器

| | `vsfiltermod`（默认） | `libass-vmod` | `libass` |
|---|---|---|---|
| 字形来自 | Windows | libass、HarfBuzz、FreeType | libass、HarfBuzz、FreeType |
| 特效来自 | 本滤镜 | 本滤镜 | libass |
| 本滤镜的标签 | 全部支持 | 全部支持 | 不支持 |
| 适合 | 日常使用，画面与 VSFilter 一致 | 查看脚本在网页播放器和独立库中的样子 | 查看脚本在 mpv 和 VLC 中的样子 |

不作选择时，滤镜始终使用自己的渲染器。

## 选用方法

| 程序 | 方法 |
|---|---|
| Aegisub | 字幕渲染器选 `CSRI/libass-vmod_textsub` |
| AviSynth | `TextSubMod("song.ass", renderer="libass-vmod")`，`MaskSubMod` 也有这个参数 |
| VapourSynth | `core.vsfm.TextSubMod(clip, file="song.ass", renderer="libass-vmod")` |
| DirectShow 播放器 | `HKEY_CURRENT_USER\Software\Gabest\VSFilterMod\Text` 下的 DWORD 值 `Libass`：0 为滤镜自己的渲染器，1 为[普通 libass](install.md#libass)，2 为 libass-vmod。改后重新打开视频 |

播放器可以在命令提示符中设置：

```cmd
reg add HKCU\Software\Gabest\VSFilterMod\Text /v Libass /t REG_DWORD /d 2 /f
```

## 画面有什么不同

绘图（`\p1`）在所有标签下都逐字节相同。使用 TrueType 字体（`.ttf`、`.ttc`）且字体包含该行全部字符时，文字大多也相同。以下情况会有差别：

- **多数 OpenType 字体（`.otf`）**，如 Noto Sans CJK、思源宋体，以及部分可变字体，如 Noto Serif JP。位置和大小相同，只有字形边缘的像素略亮或略暗，多为 10 到 30 级（共 255 级），所比较的画面中最多为 95 级。
- **字体中没有的字符**，例如 Consolas 里的日文。两个渲染器都会改用其他字体，但选中的不一定是同一款。
- **没有安装的字体**。改用 Windows 选出的替代字体，与默认渲染器相同。脚本自带字体时，先从其中选取。
- **`.otf` 字体的竖排文字**，例如 `@Noto Sans CJK SC Regular`。这里不加 [`\vert1`](tags.md#vertical-text-vert) 也是正常大小，滤镜自己的渲染器则按 Windows 给出的小字绘制。已经用更大的 `\fs` 弥补的脚本在这里会显得过大。

由字形生成内容的脚本，差别可能不止在边缘：在 [`sand.ass`](samples/sand.ass) 中，边缘稍有不同，沙粒就会不同。

> 要让每台电脑的字形一致，请随脚本附上字体，或把字体嵌入脚本（Aegisub 的“文件”菜单，“字体收集器”）。网页播放器只能使用内嵌字体和网页提供的字体。

## GPU

[滤镜的 GPU 设置](graphics-card.zh-CN.md)对 libass-vmod 同样有效。打开后，粒子、噪声和玻璃可以由 GPU 绘制，画面相同。普通 libass 不使用 GPU。

独立库和网页播放器[各有](libass-vmod-library.zh-CN.md#可选-vulkan-加速)[自己的设置](libass-vmod-web.zh-CN.md#接入播放器)。用 `/p:VmodVulkan=true` [构建](building.md#build)的滤镜也是如此，这时 GPU 还能处理这个渲染器的模糊。

## 画面不对时

先用 `vsfiltermod` 画同一行。如果同样不对，问题不在字形。如果只有 libass-vmod 不对，请检查字体：是否已安装，名称是否与脚本中完全一致，是否包含所用字符。进一步的检查顺序和源码位置见[画面差异排查](libass-vmod-diagnostics.zh-CN.md)。
