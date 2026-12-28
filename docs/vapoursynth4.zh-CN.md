# VapourSynth API 3 与 API 4

本版同时提供 `VapourSynthPluginInit` 和 `VapourSynthPluginInit2`，在 API 4 宿主中使用原有的 `vsfm.TextSubMod` 和 `vsfm.VobSub`。同一进程内只加载一套同名插件。

## 加载

以下脚本假设 DLL 和字幕在当前目录。示例用 x64 的 VapourSynth。直接采样原画面时用 RGB24 和 `blend_video=True`。

```python
from pathlib import Path
import vapoursynth as vs

root = Path.cwd()
core = vs.core
core.std.LoadPlugin(path=str(root / "VSFilterMod.dll"))
src = core.std.BlankClip(width=1280, height=720, format=vs.RGB24,
                         length=750, fpsnum=25, fpsden=1)
out = core.vsfm.TextSubMod(src, file=str(root / "example.ass"),
                           blend_video=True)
out.set_output()
```

普通字幕支持 8、10、16 位 YUV 4:2:0、4:2:2、4:4:4。高位深时可选 `accurate=True`。如果宿主使用自动加载，请省略重复的 `LoadPlugin` 调用。

## 实现和复查

两个入口使用同一套渲染器。API 4 使用 `rpGeneral` 保留与旧版相近的宿主输入缓存策略，使用 `fmParallelRequests` 并行请求输入帧。需要绘制时，新建保留原帧属性的输出帧。大尺寸 YUV 画面按行分区复制，RGB 由合成结果直接写入。宿主提供运行时。API 4 头文件来自 [VapourSynth 82](https://pypi.org/project/VapourSynth/82/)，保留原版权和 LGPL 2.1 或更新版本，许可证见 `vapoursynth/COPYING.LESSER`。

在仓库根目录运行以下命令，先用能加载 API 3 插件的参考环境生成输出，再换到配好 API 4 的 Python 环境对比。将 DLL 路径换为实际构建路径。如需加入旧版完整图鉴，两次命令都传入相同的 `--gallery example.ass`。

```powershell
python -X utf8 tests/check_vapoursynth_hosts.py .\before\VSFilterMod.dll --out ref.json
python -X utf8 tests/check_vapoursynth_hosts.py .\after\VSFilterMod.dll --out after.json --compare ref.json --modern
```

测试覆盖色度采样、位深、矩阵与范围、RGB 视频取样、时间码、顺播和跳转。`--modern` 还会验证八种不支持的输入能否被正确拒绝。
