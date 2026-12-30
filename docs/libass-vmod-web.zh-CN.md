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
- `render(ms, width, height)` 输出整帧 RGBA。`renderRegion` 返回局部像素和边界，右、下边界不包含在区域内。手动显示时记得先擦除上一帧区域。同步版 `createRenderer` 来自 `web/libass-vmod.mjs`，保留像素时传 `{ copy: true }`。
- `gpu` 可选 `'off'`、`'auto'`、`'on'` 和 Worker 专用的 `'webgpu'`。SDK 默认关闭，预览页默认“自动”。Worker 在自动模式下优先选择 WebGPU，其次尝试 WebGL 2。主线程自动模式使用 WebGL 2。自动模式根据有效区域、模糊遍数、公式计算量和数据传输开销选择是否交给 GPU。小任务留在 CPU，不计入回退。`'on'` 和 `'webgpu'` 分别优先用 WebGL 2 和 WebGPU 处理支持的任务。WebGPU 需要安全上下文、可用的设备和 WebAssembly JSPI，初始化失败时依次尝试 WebGL 2 和 CPU。
- 两种 Web GPU 接口都能加速 `\blur`、`\xblur`、`\yblur` 和 `\be` 中符合条件的步骤。Worker 的 WebGPU 还可批量计算自定义标签的 `sim` 和 `pass` 网格，执行支持的单采样 `on shape` 和 `on layer` 公式，并合成符合条件的普通图层。用 `renderer.info.gpuFeatures.includes('grid')` 检查支持情况。文字排版、未支持的公式、遮罩和 HDR 等复杂合成使用 CPU。
- 浏览器支持取决于设备、驱动、编解码器和浏览器版本。Windows 下的 Playwright WebKit 可能无法解码本地 Blob 视频。该情况下可使用静态预览，或在播放器中加载 HTTP 视频。
- `render` 和 `renderRegion` 返回的 `frame.activity` 记录本次调用的 GPU 遍数 `gpuPasses`、直接运行的粒子步数 `compiledSteps` 和解释器步数 `interpretedSteps`。跳转时包含补算的步数。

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

此模式支持完整像素、分块与蒙版包。Worker 在 GPU 端合成预乘颜色，画布结果不返回主线程。特效计算可独立选择 `gpu: 'off'`，这条路径由 CPU 执行特效，WebGPU 负责最终呈现。强制 `gpu: 'webgpu'` 时，部分特效仍需把中间结果读回 Wasm。

首层铺满画布且不透明，或透明字幕区域较大且含多笔普通绘制时，Worker 可以上传单字节覆盖率和按绘制顺序排列的指令。透明区域以预乘透明黑为底，保留第一笔绘制。裁剪边界外的辅助片段不会读取指令表，每个 32 × 32 像素区域最多处理 128 笔。片段着色器沿用软件合成的不透明度、叠色及卡拉 OK 分界规则。大蒙版按 16 × 8 像素分块，完全空白或完全覆盖的块只传索引。不完整描边只读取已生成的边缘。过密、过大或不符合条件的批次沿用原有像素或分块路径。选择条件与脚本名称、字体无关。

在透明画布上，Worker 可以用一张双通道蒙版保存字形的填充和描边。仅颜色或卡拉 OK 分界变化时，可以只更新绘制指令。对符合条件且未加滤镜的描边，WebGPU 使用渲染器原有的笔形，在同一套 8 × 8 采样网格上扩展扫描区间。可选着色器编译期间沿用软件路径。直接请求像素时仍返回普通 RGBA 数据。

强制 WebGPU 特效时，同一批串行绘制中，子像素位置、扫描线区间、尺寸和模糊参数一致的图层可以共享已计算的高斯蒙版，各自保留颜色与裁剪。普通高斯每个 32 位字传输 4 个样本，中间结果按 16 位保存。高精度覆盖率和不兼容的运行时沿用原格式。此优化减少了中间结果回读量，仍有同步开销。部署时请同时更新同一构建的 JavaScript 模块和 Wasm 文件。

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
