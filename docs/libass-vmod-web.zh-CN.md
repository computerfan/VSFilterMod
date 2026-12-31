# libass-vmod 网页播放器

[English](libass-vmod-web.md)

> r5.3.1-vmod.1 新增，作者 qwe7989199（[#13](https://github.com/computerfan/VSFilterMod/pull/13)）。

网页可以显示带[本滤镜全部标签](tags.md)的字幕。渲染器 [libass-vmod](libass-vmod.zh-CN.md) 编译为 WebAssembly，在观看者的浏览器里运行，把字幕画在视频上方的透明画布上，服务器只提供文件。

本页面向网页开发者。播放器需要[从源码构建](libass-vmod-web.md#building)，发布包中没有。

**下文的几个词：** Worker 是网页之外的浏览器线程，绘制很重的画面时网页仍然流畅。Wasm 指编译后的渲染器 `ass-vmod.wasm`。WebGPU 和 WebGL 2 是浏览器使用 GPU 的两种途径。

## 试看字幕

1. [构建](libass-vmod-web.md#building)会生成单个文件 `libass-vmod.html`，双击即可打开。内置示例不需要联网或安装字体。
2. 点击“打开文件”或拖入 ASS、SSA 或 SRT 字幕。需要本机字体时，点“本地资源”里的“使用系统字体”并允许浏览器访问。也可以直接拖入 TTF、OTF 或 TTC。贴图请带上字幕引用的 PNG。
3. 可一起拖入浏览器能解码的视频。在“透明叠加”下只绘制字幕。玻璃折射、读取背景的混合模式等请用“视频合成”。本地文件在浏览器内处理。
4. 拖动时间轴预览。修改字幕后按 Ctrl+Enter 应用。“保存字幕”会下载文件。旧编码文件可以预览，转成 UTF-8 后才能在页面编辑。
5. 右侧“实测帧率”统计实际显示的画面。没有视频时按每秒 30 帧逐帧预览，渲染过慢会放慢播放，避免连续追帧。载入视频后始终跟随媒体时间。

### 预览模拟特效

打开 `smoke.ass`，加载 Segoe UI Black 后保持“自动”，从头播放。烟雾从第 1 秒开始。支持 WebGPU 和 WebAssembly JSPI 时，“已选后端”应为 WebGPU，“渲染线程”应为 Worker。自动模式会在后台编译公式，前几帧可能由 CPU 绘制。“本帧 GPU 处理”显示实际执行的计算遍数，一帧可以有很多遍。

![预览页中冒烟的文字，右侧面板的 GPU 加速为自动，已选后端为 WebGPU](img/web-preview.webp)

`sand.ass`（Georgia 粗体）和 `splash.ass`（Segoe UI Black）内嵌了粒子程序。预览时观察“本帧粒子模拟”。“Wasm 编译”表示浏览器直接在 CPU 上运行经过校验和指令计数的程序。“解释器”表示使用 WAMR。“—”表示这一帧无需推进粒子，例如重复显示已有画面。粒子步数与 GPU 遍数单独统计。

建议播放时保持“自动”。粒子的位置和速度在 CPU 上更新，形状和颜色公式可以交给 WebGPU，普通图层还可以在同一次 GPU 计算中完成混合。画面里只有小片区域需要着色时，上传和读回数据可能比 CPU 直接算更慢。这时即使“已选后端”显示 WebGPU，“本帧 GPU 处理”也可能为 0。要对照两条路径，可在“GPU 加速”中选“WebGPU”，再看实际遍数和帧率。

模拟的步长和重复次数由字幕决定。直接跳到一段模拟的末尾时，渲染器需要从最近的检查点补算。只支持 WebGL 2 或 CPU 的浏览器仍能渲染这些公式，播放速度取决于处理器性能。

有些浏览器支持 Worker，但没有 `OffscreenCanvas`。这时“自动”仍可在 Worker 里运行 Wasm，在主线程显示画面。手动选“WebGL 2”会在主线程尝试 GPU 加速。切换时保留播放位置、已加载字体和未应用的编辑内容。

### 系统字体

以 `splash.ass` 为例，拖到 1.5 秒，点缺字提示中的“使用系统字体”。成功后“本地资源”会列出系统提供的 Segoe UI Black，当前帧会自动重绘。若按钮不可用、权限被拒绝或浏览器没有返回这款字体，可点“打开文件”，把 Windows 字体路径 `C:\Windows\Fonts\seguibl.ttf` 粘贴到文件名框。无需重新打开字幕。

预览页仅在点击按钮时通过 [Local Font Access API](https://developer.mozilla.org/docs/Web/API/Window/queryLocalFonts) 请求字体列表。该接口需要安全上下文和浏览器支持，网页部署请用 HTTPS 或本机地址。部分浏览器会限制离线文件的权限。字体列表和读取的文件只在当前页面内存中使用，不会上传或写入导出的字幕。换字幕、应用修改时会重新匹配，点“停用系统字体”会卸载页面读取的系统字体。撤销网站授权请使用浏览器的网站设置。

示例按文字对白的样式、行内 `\fn`、粗斜体和常见 SRT 字体标签预加载，按家族名、全名和 PostScript 名查找。每次按需读取最多 32 个字体，合计最多 128 MiB。字幕内嵌和手动导入的字体会先交给渲染器。资源列表显示预加载的字体，具体字形由 libass 选择。旧编码、压缩对白、复杂动态标签或字体别名可能无法预先识别，可手动补充字体。播放器 SDK 不会自行请求本机权限。

## 接入播放器

将 `web/` 原样放到站点目录，保留内部文件名和相对路径。`.mjs` 的响应类型用 `text/javascript`，`.wasm` 用 `application/wasm`。本机可在解压目录运行以下命令，再打开 [示例页](http://127.0.0.1:8000/web/demo/)。

```sh
python -m http.server 8000 --bind 127.0.0.1
```

给网页中的 `<video>` 覆盖一层专用的透明 `<canvas>`，两者的有效画面范围应一致。下面的 ES 模块直接使用内置矢量示例。`web/demo/player.mts` 是带字体、贴图和本地文件处理的 TypeScript 示例。

```js
import { createWorkerRenderer } from './web/worker.mjs';

const response = await fetch('./web/demo/sample.ass');
if (!response.ok) throw new Error('无法读取示例字幕');
const subtitles = await createWorkerRenderer({
  script: await response.arrayBuffer(),
  gpu: 'auto',
});
const stop = subtitles.attach(
  document.querySelector('video'),
  document.querySelector('canvas'),
  { onVideo: false, onError: console.error },
);
console.log(subtitles.info);
// 卸载播放器时调用 stop() 和 subtitles.destroy()
```

- 常规播放使用 Worker，默认只传输字幕所在区域。`attach` 自动处理暂停、跳转和视频尺寸变化。`onVideo: true` 会读取视频并输出合成后的整帧。跨域视频需要服务端允许 CORS，在设置视频地址前先设置 `video.crossOrigin = 'anonymous'`。
- 播放中优先使用视频帧的 `mediaTime`，暂停和跳转时读取 `currentTime`，两个时钟均与滤镜一样舍入到最接近的 100 纳秒，再叠加 `offsetMs`。`onFrame` 收到实际绘制时使用的时间。直接调用 `render` 时仍可传入小数毫秒。渲染跟不上时只保留最新待绘时间。暂停时换字幕、补字体、添加图片或更新流式对白会重绘。为避免循环，从 `onFrame` 同步发起的更新不会再次触发暂停重绘。
- `script` 可传字符串或文件字节。`fonts` 和 `pictures` 是文件名到字节的映射。`defaultFont` 填写字体内部的家族名。找不到请求的家族且没有指定默认字体时，先用附件里第一个可用的家族。如果系统正好安装了请求的家族，仍可能与浏览器选到不同的字形。即使字体文件相同，字形边缘也可能与滤镜自己的渲染器略有不同，见[画面有什么不同](libass-vmod.zh-CN.md#画面有什么不同)。
- 对于玻璃折射、混合模式和调用 `video(x,y)` 的自定义效果，透明帧的 `readsVideo` 会提示宿主需要背景。可用同一时间和 `{ background }` 重新调用 `render`，传入整帧不透明 RGBA。`attach` 默认不读取视频，预先知道脚本需要背景时请启用 `onVideo: true`。
- [`\motionblur`](tags.md#flat-line-motion-blur) 和 [`\shutter`](tags.md#motion-blur-shutter) 的计算需要帧率，而浏览器不提供这一信息。渲染器使用脚本的 `VideoFPS`，脚本没有写明则按 25 计算。已知视频帧率时，请用 `setVideo(fps)` 告知。
- 播放 Matroska 时，把编解码器私有数据交给 `load`，再用 `push(packet, startMs, endMs)` 逐条传入 UTF-8 字幕包，格式为 `ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text`。`discard(throughMs)` 删除已结束的字幕，跳转时用 `discard()` 清空。`load` 失败时保留原来的字幕，网页提供的附件会保留到销毁为止。`info.track` 给出脚本尺寸、现有的字幕条数和结束时间。
- 加载之后，可用 `addFont`、`addPNG` 和 `setDefaultFont` 补充缺少的内容。
- `render(ms, width, height)` 输出整帧 RGBA，设置 `premultiplied` 后为预乘颜色。`renderRegion` 返回局部像素和边界，右、下边界不包含在区域内。手动显示时记得先擦除上一帧区域。传入 `{ bitmap: true }` 可以让画面留在显存里，见[整帧绘制](#整帧绘制)。同步版 `createRenderer` 来自 `web/libass-vmod.mjs`，保留像素时传 `{ copy: true }`。
- `gpu` 可选 `'off'`、`'auto'`、`'on'` 和 Worker 专用的 `'webgpu'`。SDK 默认关闭，预览页默认“自动”。Worker 在自动模式下优先选择 WebGPU，其次尝试 WebGL 2。主线程自动模式使用 WebGL 2。自动模式根据有效区域、模糊遍数、公式计算量和数据传输开销选择是否交给 GPU，内容很多的画面可以[整帧](#整帧绘制)交给 WebGPU。小任务留在 CPU，不计入回退。`'on'` 和 `'webgpu'` 分别优先用 WebGL 2 和 WebGPU 处理支持的任务。WebGPU 需要安全上下文、可用的设备和 WebAssembly JSPI，初始化失败时依次尝试 WebGL 2 和 CPU。
- 两种 Web GPU 接口都能加速 `\blur`、`\xblur`、`\yblur` 和 `\be` 中符合条件的步骤。Worker 的 WebGPU 还可批量计算自定义标签的 `sim` 和 `pass` 网格，执行支持的单采样 `on shape` 和 `on layer` 公式，并合成符合条件的普通图层。用 `renderer.info.gpuFeatures.includes('grid')` 检查支持情况。文字排版、未支持的公式和亮度超过白色的光（HDR）使用 CPU。`gpuFeatures` 包含 `'light'` 时，即使画面由 CPU 绘制，[`\bloom`](tags.md#glow-bloom) 的光晕、[`\rays`](tags.md#light-rays-rays) 的光线和[镜头虚化](tags.md#depth-of-field-dof)也由 WebGPU 计算。包含 `'frames'` 时可以[整帧绘制](#整帧绘制)。
- 浏览器支持取决于设备、驱动、编解码器和浏览器版本。Windows 下的 Playwright WebKit 可能无法解码本地 Blob 视频。该情况下可使用静态预览，或在播放器中加载 HTTP 视频。
- `render` 和 `renderRegion` 返回的 `frame.activity` 记录本次调用的 GPU 遍数 `gpuPasses`、直接运行的粒子步数 `compiledSteps` 和解释器步数 `interpretedSteps`。跳转时包含补算的步数。

加载后可用 `setGPU` 更换后端。`info.passes` 是 GPU 执行的次数，`info.fallbacks` 是改由 CPU 重算的次数，`info.gpuError` 是出错时的说明。更换后端时计数清零。

在支持的 Worker 上，`renderer.info.gpuFeatures.includes('particles')` 表示 WebGPU 可处理符合条件的密集运动矢量绘制。字幕里的仿真程序仍由 CPU 推进，普通文字无需启用这个功能。可以同时检查 `frame.activity.gpuPasses` 和 `frame.activity.compiledSteps` 了解这一帧的执行情况。

## 字体

浏览器不会向网页提供系统字体，请由网页传入字体文件，或把字体嵌入脚本。

字幕里的 `[Fonts]` 和调用者提供的字体都能参与缺字回退。先尝试文字指定的家族。缺字时优先检查附件中与 `defaultFont` 匹配的家族，再按附件顺序检查其余字体。内嵌字体在外部字体之前，TTC 按文件内顺序处理。家族名按字体内部的名称表匹配，支持本地化名称。基字和附标尽量使用同一字体。加载后仍可用 `addFont` 补充字体，下一帧会重建文字缓存。

## 直接在 Worker 上显示

使用自己的播放时钟时，可以把一个尚未调用过 `getContext` 的画布交给 Worker。这样只把边界和活动计数传回主线程，字幕像素留在 Worker 中。下面的 `worker` 已载入脚本和字体。

```js
const surface = document.querySelector('canvas').transferControlToOffscreen();
await worker.setCanvas(surface, { accelerated: true });
const frame = await worker.present(timeMs, width, height);
console.log(worker.presentation, frame.bounds, frame.activity);
```

默认显示透明字幕。复用静态背景时先调用 `setBackground`，再给 `present` 加上第四个参数 `{ background: 'cached' }`。请求按顺序执行，建议等上一帧完成后只提交最新时间。需要读取像素时使用 `renderRegion` 或 `render`。`setCanvas(null)` 会释放显示目标，原 HTML 画布的控制权无法转回，重新接管请换一个元素。

`accelerated` 默认为 `false`。打开后，Worker 会检查 WebGL 2、位图传输和透明度往返结果。通过时 `worker.presentation` 为 `'webgl2'`，不支持或检查失败时用 `'2d'`。这是画布呈现方式，公式和粒子用哪个设备计算仍看 `worker.info.gpu`。不同画布的读回路径可能在半透明颜色的舍入边界相差 1 级，逐字节对照请直接取渲染结果。浏览器没有 `OffscreenCanvas` 时，使用下文的 `attach` 或在主线程显示 `renderRegion` 结果。

要让 Worker 直接写入 WebGPU 画布，请给新的 OffscreenCanvas 传入 `{ accelerated: 'webgpu' }`。成功时 `worker.presentation` 为 `'webgpu'`。该模式需要安全上下文和可用的 WebGPU 设备。初始化失败会拒绝请求，重新选择其他后端时请使用新画布。设备丢失后请重建画布和渲染器。设备的其他错误也一样，此后 `present` 会一直拒绝。宽或高超过设备最大纹理（通常为 8192 像素）的画布也会被拒绝。提交完成仅表示命令已排入队列。

由 [GPU 整帧绘制](#整帧绘制)的画面会从显存直接送到画布，三种呈现方式都是如此。以下内容说的是 CPU 绘制的画面。

此模式支持完整像素、分块与蒙版包。Worker 在 GPU 端合成预乘颜色，画布结果不返回主线程。特效计算可独立选择 `gpu: 'off'`，这条路径由 CPU 执行特效，WebGPU 负责最终呈现。强制 `gpu: 'webgpu'` 时，部分特效仍需把中间结果读回 Wasm。

首层铺满画布且不透明，或透明字幕区域较大且含多笔普通绘制时，Worker 可以上传单字节覆盖率和按绘制顺序排列的指令。透明区域以预乘透明黑为底，保留第一笔绘制。裁剪边界外的辅助片段不会读取指令表，每个 32 × 32 像素区域最多处理 128 笔。片段着色器沿用软件合成的不透明度、叠色及卡拉 OK 分界规则。大蒙版按 16 × 8 像素分块，完全空白或完全覆盖的块只传索引。不完整描边只读取已生成的边缘。过密、过大或不符合条件的批次沿用原有像素或分块路径。选择条件与脚本名称、字体无关。

在透明画布上，Worker 可以用一张双通道蒙版保存字形的填充和描边。仅颜色或卡拉 OK 分界变化时，可以只更新绘制指令。对符合条件且未加滤镜的描边，WebGPU 使用渲染器原有的笔形，在同一套 8 × 8 采样网格上扩展扫描区间。可选着色器编译期间沿用软件路径。直接请求像素时仍返回普通 RGBA 数据。

强制 WebGPU 特效时，同一批串行绘制中，子像素位置、扫描线区间、尺寸和模糊参数一致的图层可以共享已计算的高斯蒙版，各自保留颜色与裁剪。普通高斯每个 32 位字传输 4 个样本，中间结果按 16 位保存。高精度覆盖率和不兼容的运行时沿用原格式。此优化减少了中间结果回读量，仍有同步开销。部署时请同时更新同一构建的 JavaScript 模块和 Wasm 文件。

## 整帧绘制

GPU 可以替 CPU 完成单个步骤，例如一次模糊、一个光晕、一个图层，每一步都要把数据送过去再取回来。一帧里这样的步骤多了，复制数据的时间会超过计算本身。因此，支持 WebGPU 的 Worker 可以把整帧交给 GPU，做法与[滤镜](graphics-card.zh-CN.md)相同：

1. CPU 读取脚本，生成每个字的形状、颜色和位置。
2. 这些内容一次性交给 GPU。GPU 按顺序叠放，并计算光晕、光线、玻璃和镜头虚化。
3. 完成的画面留在显存里，不经过网页的内存就显示出来。

浏览器绘制网页也是这样：Chrome 有一个专门的进程，[把绘制列表和视频帧画成显存里的图块](https://developer.chrome.com/docs/chromium/renderingng-architecture)，再在那里拼成网页。

渲染器会自己判断这样是否更快，规则[与滤镜相同](graphics-card.zh-CN.md)：如果最近 8 帧里有 3 帧让 CPU 花了超过 4 毫秒，就由双方轮流绘制，之后由较快的一方继续。浏览器生成着色器大约需要一秒，在此之前由 CPU 绘制。`createWorkerRenderer` 的 `wholeFrames` 选项可以替它决定：`true` 表示每一帧都由 GPU 绘制，`false` 表示都不用。

**能快多少**取决于画面内容。下面是在装有 GeForce RTX 5070 的电脑上每帧的用时，第一行为 960 × 540，示例脚本为 1920 × 1080：

| 脚本 | CPU | GPU 单独步骤 | 整帧绘制 |
|---|---|---|---|
| 三处光晕、光线、玻璃和带抖动的模糊 | 232 ms | 24 ms | 5 ms |
| [banner.ass](samples/banner.ass) | 570 ms | 523 ms | 478 ms |
| [sparks.ass](samples/sparks.ass) | 44 ms | 32 ms | 36 ms |
| [lettering.ass](samples/lettering.ass) | 14 ms | 10 ms | 13 ms |

光的效果收益最大。如果时间主要花在脚本自带的标签或大量小图形上，整帧绘制差别不大；单独步骤更快时，渲染器会改回单独步骤。

浏览器支持时 `info.gpuFeatures` 包含 `'frames'`，留在显存里的每一帧 `frame.activity.gpuFrame` 为 `true`。

使用 `attach`、`drawRegion` 和 `present` 时网页不用做任何事。画面留在显存里时，`attach` 传给 `onFrame` 的帧没有 `data`。

**自己显示画面的网页**可以要求返回 [`ImageBitmap`](https://developer.mozilla.org/zh-CN/docs/Web/API/ImageBitmap)，不取像素。它指向显存里的一幅画面，Worker 把它交给网页时不用复制：

```js
const { bitmap, bounds } = await worker.renderRegion(timeMs, width, height, { bitmap: true });
context.clearRect(0, 0, width, height);
if (bitmap) {
  context.drawImage(bitmap, bounds.left, bounds.top);
  bitmap.close();
}
```

- 位图与 `bounds` 一样大，画面上没有内容时为 `null`。
- CPU 绘制的帧同样以位图返回，网页只需要一种写法。
- **用完后请调用 `close()`。** 一幅 1080p 画面占 8 MB。不调用时，要等[浏览器下一次回收垃圾](https://developer.mozilla.org/docs/Web/API/OffscreenCanvas/transferToImageBitmap)才会释放。
- 传入 `background` 时没有位图。这样的帧也由 GPU 绘制，但完成的画面会以 `data` 返回。

**实时绘制不过来的脚本**可以提前绘制：创建多个渲染器，各用一个 Worker，每个负责几帧，画好的位图留在显存里等待显示。每个渲染器有自己的内存。1920 × 1080 下，[示例脚本](samples/README.md)每个占 90 到 190 MB 内存；显存从普通文字的 3 MB 到大范围光晕的几十 MB 不等。网页[无法得知](https://developer.mozilla.org/docs/Web/API/GPUSupportedLimits)显存有多大，所以请限制等待显示的位图数量：120 幅 1920 × 1080 的画面占 1 GB。

**需要知道的事：**

- **末位可能不同。** WebGPU 的着色器[没有 64 位数字](https://www.w3.org/TR/WGSL/#floating-point-types)，而 CPU 有几处用到。柔和的光里，像素最多相差 3 级（共 255 级）。画面由 CPU 绘制、光由 GPU 计算时，亮度与 CPU 的相同，但很多光晕叠在一起的地方，[舍入图案](tags.md#fine-noise-instead-of-steps-dither)里的个别像素可能差得更多。对照画面时请用 `gpu: 'off'`。
- **有些内容会让画面在中途返回 CPU，** 每次多一趟往返：用 `video(x,y)` 读取画面的自定义图层和填充、[卡片上的遮罩](tags.md#a-matte-on-the-card-card)、上面有阴影的玻璃、随 [`\shutter`](tags.md#motion-blur-shutter) 移动的文字上的 `\rays`，以及亮度超过白色的光。带[抖动](tags.md#fine-noise-instead-of-steps-dither)的行、`\mask` 和其他自定义图层不会。
- **很宽的光晕每个要多跑一趟。** GPU 一次做的工作量有上限，否则较慢的显卡会失去响应。铺满整帧的光晕，1280 × 720 时半径可到 81 像素，1920 × 1080 时可到 36 像素；半径更大的光晕由单独的步骤计算。
- **[多线程版播放器](#在网站启用多线程)**没有整帧绘制，GPU 只负责单个步骤。

## 在 Worker 中复用静态背景

只打开字幕时，预览页把内置背景发送给 Worker 一次。播放器也可以使用同一接口。下面的 `rgba` 是不带行尾填充的 RGBA 字节数组，`worker` 来自 `createWorkerRenderer`。

```js
await worker.setBackground(rgba, width, height);
const frame = await worker.render(timeMs, width, height, { background: 'cached' });
await worker.setBackground(null);
```

`setBackground` 保存当时的像素副本，调用者之后仍可使用原数组。改变画面尺寸或更换背景后要重新设置。视频播放时继续传入当前帧。接口不会把重复使用同一个数组的视频当成静态画面。透明字幕可以使用 `renderRegion`，只返回包含字幕的矩形。

## 在网站启用多线程

Worker 可在加载 Wasm 时并行初始化图形后端。更新时同时替换所用目录的脚本、图形模块和 Wasm，并更新缓存版本。单线程和多线程目录各自使用配套文件。

包含 `web/parallel/` 的包可以在跨源隔离页面上启用并行 Worker。站点可为页面配置 `Cross-Origin-Opener-Policy` 为 `same-origin`，`Cross-Origin-Embedder-Policy` 为 `require-corp`，并确保字体、视频等跨源资源允许加载。确认 `crossOriginIsolated` 为真且可以访问 `SharedArrayBuffer`。打开 `web/demo/?parallel=1` 后，悬停在“渲染线程”上查看助手线程数。初始化失败时示例会重试普通 Worker。双击打开的单文件版和普通 HTTP 示例都默认使用普通 Worker。

播放器自行集成时，在 `createWorkerRenderer` 的选项中设置 `workerURL: new URL('./web/parallel/render-worker.mjs', import.meta.url)`。让它加载同目录下配套的 Wasm。调用者可以在初始化失败后去掉 `workerURL` 重试。用 `worker.info.threaded` 和 `worker.info.helpers` 确认实际配置。默认构建最多启用 7 个助手，按浏览器报告的硬件线程数减半后取较小值。

## 源码和许可

压缩包中 `source.zip` 包含对应源码、测试和 SIMDe 头文件。构建命令和各接口声明的链接见英文说明 `libass-vmod-web.md`。构建时可以把 `SIMDE_INCLUDE_DIR` 指向源码内 `third_party/simde` 的绝对路径。`BUILD.txt` 记录构建版本，`SHA256SUMS` 用来校验包内文件。许可证见 `LICENSE` 和 `licenses/`。Web 镜头计算使用了 [AMD AOCL-LibM 的部分多项式系数](https://github.com/amd/aocl-libm-ose/tree/155b5ab00879dd0d4fcf89aa602415ced5546218/src/optimized)，许可声明见 `licenses/AOCL-LibM.txt`。

与滤镜自己的渲染器对照的方法和结果见[画面差异排查](libass-vmod-diagnostics.zh-CN.md)。
