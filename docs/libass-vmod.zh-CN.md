# libass-vmod 网页播放器

> 自 r5.3.1-vmod.1 起提供，作者 qwe7989199（[#13](https://github.com/computerfan/VSFilterMod/pull/13)）。

libass-vmod 用 libass、HarfBuzz 和 FreeType 处理文字，字幕解析、特效和合成与 VSFilterMod 共用代码。已有功能以 VSFilterMod 自己的渲染器为对照。Windows 版 `VSFilterMod.dll` 内含这个渲染器，默认仍使用原来的 VSFilterMod，普通 libass 也保留，选用方法见[英文说明](libass-vmod.md#windows-and-native-players)。发布包只有 Windows 插件，网页播放器和独立库需要[从源码构建](libass-vmod.md#building)。

## 直接看效果

1. 解压后双击 `libass-vmod.html`。单独复制这个文件也能打开，内置示例不需要联网或安装字体。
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

### 在 Worker 中复用静态背景

只打开字幕时，预览页把内置背景发送给 Worker 一次。播放器也可以使用同一接口。下面的 `rgba` 是不带行尾填充的 RGBA 字节数组，`worker` 来自 `createWorkerRenderer`。

```js
await worker.setBackground(rgba, width, height);
const frame = await worker.render(timeMs, width, height, { background: 'cached' });
await worker.setBackground(null);
```

`setBackground` 保存当时的像素副本，调用者之后仍可使用原数组。改变画面尺寸或更换背景后要重新设置。视频播放时继续传入当前帧。接口不会把重复使用同一个数组的视频当成静态画面。透明字幕可以使用 `renderRegion`，只返回包含字幕的矩形。

### 直接在 Worker 上显示

使用自己的播放时钟时，可以把一个尚未调用过 `getContext` 的画布交给 Worker。这样只把边界和活动计数传回主线程，字幕像素留在 Worker 中。下面的 `worker` 已载入脚本和字体。

```js
const surface = document.querySelector('canvas').transferControlToOffscreen();
await worker.setCanvas(surface, { accelerated: true });
const frame = await worker.present(timeMs, width, height);
console.log(worker.presentation, frame.bounds, frame.activity);
```

默认显示透明字幕。复用静态背景时先调用 `setBackground`，再给 `present` 加上第四个参数 `{ background: 'cached' }`。请求按顺序执行，建议等上一帧完成后只提交最新时间。需要读取像素时使用 `renderRegion` 或 `render`。`setCanvas(null)` 会释放显示目标，原 HTML 画布的控制权无法转回，重新接管请换一个元素。

`accelerated` 默认为 `false`。打开后，Worker 会检查 WebGL 2、位图传输和透明度往返结果。通过时 `worker.presentation` 为 `'webgl2'`，不支持或检查失败时用 `'2d'`。这是画布呈现方式，公式和粒子用哪个设备计算仍看 `worker.info.gpu`。不同画布的读回路径可能在半透明颜色的舍入边界相差 1 级，逐字节对照请直接取渲染结果。浏览器没有 `OffscreenCanvas` 时，使用下文的 `attach` 或在主线程显示 `renderRegion` 结果。

### 在网站启用多线程

Worker 可在加载 Wasm 时并行初始化图形后端。更新时同时替换所用目录的脚本、图形模块和 Wasm，并更新缓存版本。单线程和多线程目录各自使用配套文件。

包含 `web/parallel/` 的包可以在跨源隔离页面上启用并行 Worker。站点可为页面配置 `Cross-Origin-Opener-Policy` 为 `same-origin`，`Cross-Origin-Embedder-Policy` 为 `require-corp`，并确保字体、视频等跨源资源允许加载。确认 `crossOriginIsolated` 为真且可以访问 `SharedArrayBuffer`。打开 `web/demo/?parallel=1` 后，悬停在“渲染线程”上查看助手线程数。初始化失败时示例会重试普通 Worker。双击打开的单文件版和普通 HTTP 示例都默认使用普通 Worker。

播放器自行集成时，在 `createWorkerRenderer` 的选项中设置 `workerURL: new URL('./web/parallel/render-worker.mjs', import.meta.url)`。让它加载同目录下配套的 Wasm。调用者可以在初始化失败后去掉 `workerURL` 重试。用 `worker.info.threaded` 和 `worker.info.helpers` 确认实际配置。默认构建最多启用 7 个助手，按浏览器报告的硬件线程数减半后取较小值。

### 复测整段播放

从源码根目录执行下面的命令，使用 Playwright 的 Chromium Headless Shell。示例直接传入 Georgia 粗体文件，无需授权访问系统字体库。替换字幕和资源路径即可测试其他脚本。

```powershell
python -m playwright install chromium --only-shell
python src/libass-vmod/tests/preview.py bin/libass-vmod-web/libass-vmod.html docs/samples/sand.ass C:/Windows/Fonts/georgiab.ttf --modes auto webgpu auto --report playback.json
```

每轮从头播放到结尾，使用内置 960 × 540 背景，核对每个 30 fps 时间点。报告中的 `fps` 按首末两次画布提交间隔计算，`workerMs` 包含任务往返，`gpuPasses` 是实际 GPU 遍数。单帧耗时的倒数无法反映等待刷新、合成和偶发长帧的影响。连接真实视频后的帧率还受视频尺寸、解码和媒体时钟影响。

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
- 播放中优先使用视频帧的 `mediaTime`，暂停和跳转时读取 `currentTime`，两个时钟均按原版 CSRI 将秒数舍入到最接近的 100 纳秒，再叠加 `offsetMs`。`onFrame` 收到实际绘制时使用的时间。直接调用 `render` 时仍可传入小数毫秒。渲染跟不上时只保留最新待绘时间。暂停时换字幕、补字体、添加图片或更新流式对白会重绘。为避免循环，从 `onFrame` 同步发起的更新不会再次触发暂停重绘。
- `script` 可传字符串或文件字节。`fonts` 和 `pictures` 是文件名到字节的映射。`defaultFont` 填写字体内部的家族名。找不到请求的家族且没有指定默认字体时，先用附件里第一个可用的家族。如果系统正好安装了请求的家族，仍可能与浏览器选到不同的字形。用同一个字体文件对照原版，仍可能存在 GDI 与 FreeType 的字形轮廓差异。
- 对于玻璃折射、混合模式和调用 `video(x,y)` 的自定义效果，透明帧的 `readsVideo` 会提示宿主需要背景。可用同一时间和 `{ background }` 重新调用 `render`，传入整帧不透明 RGBA。`attach` 默认不读取视频，预先知道脚本需要背景时请启用 `onVideo: true`。
- `render(ms, width, height)` 输出整帧 RGBA。`renderRegion` 返回局部像素和边界，右、下边界不包含在区域内。手动显示时记得先擦除上一帧区域。同步版 `createRenderer` 来自 `web/libass-vmod.mjs`，保留像素时传 `{ copy: true }`。
- `gpu` 可选 `'off'`、`'auto'`、`'on'` 和 Worker 专用的 `'webgpu'`。SDK 默认关闭，预览页默认“自动”。Worker 在自动模式下优先选择 WebGPU，其次尝试 WebGL 2。主线程自动模式使用 WebGL 2。自动模式根据有效区域、模糊遍数、公式计算量和数据传输开销选择是否交给 GPU。小任务留在 CPU，不计入回退。`'on'` 和 `'webgpu'` 分别优先用 WebGL 2 和 WebGPU 处理支持的任务。WebGPU 需要安全上下文、可用的设备和 WebAssembly JSPI，初始化失败时依次尝试 WebGL 2 和 CPU。
- 两种 Web GPU 接口都能加速 `\blur`、`\xblur`、`\yblur` 和 `\be` 中符合条件的步骤。Worker 的 WebGPU 还可批量计算自定义标签的 `sim` 和 `pass` 网格，执行支持的单采样 `on shape` 和 `on layer` 公式，并合成符合条件的普通图层。用 `renderer.info.gpuFeatures.includes('grid')` 检查支持情况。文字排版、未支持的公式、遮罩和 HDR 等复杂合成使用 CPU。
- 浏览器支持取决于设备、驱动、编解码器和浏览器版本。Windows 下的 Playwright WebKit 可能无法解码本地 Blob 视频。该情况下可使用静态预览，或在播放器中加载 HTTP 视频。
- `render` 和 `renderRegion` 返回的 `frame.activity` 记录本次调用的 GPU 遍数 `gpuPasses`、直接运行的粒子步数 `compiledSteps` 和解释器步数 `interpretedSteps`。跳转时包含补算的步数。

在支持的 Worker 上，`renderer.info.gpuFeatures.includes('particles')` 表示 WebGPU 可处理符合条件的密集运动矢量绘制。字幕里的仿真程序仍由 CPU 推进，普通文字无需启用这个功能。可以同时检查 `frame.activity.gpuPasses` 和 `frame.activity.compiledSteps` 了解这一帧的执行情况。

## 复测常规 ASS

源码中的 `src/libass-vmod/tests/compare_web.py` 在同一浏览器中交替调用 JASSUB 和 libass-vmod，使用同一个字体文件、脚本、时钟和分辨率。准备好 Python Playwright、Chromium Headless Shell、esbuild 和 JASSUB 2.5.40 后，在源码根目录运行以下示例。第一个参数是构建目录。

```sh
python src/libass-vmod/tests/compare_web.py build-parallel --jassub node_modules/jassub --font C:/Windows/Fonts/arial.ttf --width 1920 --isolated --offscreen --accelerated --rounds 7 --frames 84 --report common.json
python src/libass-vmod/tests/compare_web.py build-parallel --jassub node_modules/jassub --language zh --font C:/Windows/Fonts/simhei.ttf --width 1920 --isolated --offscreen --accelerated --rounds 7 --frames 84 --report common-zh.json
```

两条命令使用跨源隔离和多线程构建，交给 Worker 直接呈现。计时从发出请求到画布提交，包含线程通信。每轮预热 10 帧，再计时 84 帧。分别取 7 轮平均耗时的中位数，再相除。加 `--profile` 可单独分析 Worker 内部和消息往返。报告保留首帧、逐帧样本、P95、超出 30 或 60 fps 帧预算的次数、画面覆盖和字体指纹。两种排版引擎的轮廓可能不同。VSFilterMod 扩展和完整播放应当单独测量。

## 与 computerfan 主线对照

[画面差异排查指南](libass-vmod-diagnostics.zh-CN.md) 列出了标签入口、实际字体、遮罩与快门的检查顺序，说明如何区分缺字回退和数值舍入，并提供混合特效、回跳和粒子批量绘制的复现命令。

在 Windows 上，`parity.py --exact --web` 可同时检查原版、插件、独立库和 Node 中的 Wasm。给 `browser.py` 加上 `--upstream` 可以用同一个原版 DLL 检查浏览器主线程和 Worker。具体命令见英文说明的 Verification 一节。

每个启用的标签取一组样例，比较 640 × 270 画面在 2200 毫秒时的结果。测试使用本机 Arial 和 Times New Roman，分发包不含这些字体。网页视频输出按不透明 RGBA 对照。其他字号、旋转角度、缺字回退和合成字重仍可能影响画面。复现某段字幕时，建议同时提供常规、粗体和斜体的原始字体文件。

### 时间轴和跳转

`timeline.py` 在每组字幕上连续采样 19 次，包含起止边界、非整数毫秒、重复时间点和倒序跳转。原版 CSRI 将秒数舍入到最接近的 100 纳秒，测试会将相同时间点传给以毫秒为单位的 Web API。`browser.py --timeline` 用同一组输入复测主线程和 Worker。

在本机用 `computerfan/master` 的 `490ea8c` 作参照，134 个样例共采样 2,546 次，含 421 次空白画面和 274 种不同的 RGBA 帧哈希。两种 libass-vmod CSRI 入口均与主线逐字节一致。Node/Wasm 与独立库的可见像素也全部一致。

### 原版完整场景

`samples.py` 按原始内容回放 `docs/samples` 下的 11 份 ASS，包括运动示例、玻璃、灯光、景深、烟雾和粒子程序。每份字幕连续采样 10 次，含两次回看。`browser.py --samples` 可用相同的脚本、时间点和字体文件回放。

本机 512 × 288 的 110 次采样全部通过 `--exact`。Windows 插件和独立库的 CSRI 与主线逐字节一致。指定同一批字体的 C 与 Wasm 输出一致，原生 CPU 与 Vulkan 输出也一致。

额外的 `--controls` 测试保留 `sand.ass` 和 `splash.ass` 的粒子程序与时间轴，只把文字换成相同的矢量轮廓，20 次采样与原版全部一致。`sand.ass` 根据字形覆盖率生成初始粒子，字形的细微差异可能影响之后的粒子分布。矢量对照单独统计。

### 字体兼容性

字幕里的 `[Fonts]` 和调用者提供的字体都能参与缺字回退。先尝试文字指定的家族。缺字时优先检查附件中与 `defaultFont` 匹配的家族，再按附件顺序检查其余字体。内嵌字体在外部字体之前，TTC 按文件内顺序处理。家族名按字体内部的名称表匹配，支持本地化名称。基字和附标尽量使用同一字体。加载后仍可用 `addFont` 补充字体，下一帧会重建文字缓存。

Windows 未提供字体附件且未设默认家族时，如果 DirectWrite 找不到请求的家族，libass-vmod 会查询本机 GDI 的替代家族。浏览器不读取系统字体。要在两端复现同一次选字，应传入相同的字体文件并指定默认家族。匹配的字体缺少某个字符时仍可能显示缺字符号。

以下为 2026-12-29 在 Windows x64 上使用 `computerfan/master` 的 `490ea8c` 所做的回归。每帧 640 × 270，在 2200 毫秒时渲染。CSRI 比较包括反向覆盖率，网页视频比较使用不透明 RGBA。字体调查独立于标签样例。

| 对照范围 | 完全一致的帧 |
| --- | ---: |
| 原版与 libass-vmod 的固定标签样例 | 134 / 134 |
| 65 个字体家族，Windows 插件与独立库的 CSRI | 924 / 924 |
| 传入相同字体文件，原生 C API 与 Node 中的 Wasm | 924 / 924 |
| Windows 系统选字的 CSRI 与指定文件的 Wasm | 912 / 924 |
| Windows 系统选字的 CSRI 与按原版主字体重测的 Wasm | 924 / 924 |
| 原版 GDI 与指定文件的 Wasm | 912 / 924 |
| 原版 GDI 与按原版主字体重测的 Wasm | 924 / 924 |
| 原版 GDI 与 libass-vmod 的 CSRI | 924 / 924 |

**已知选字差异**　有 12 帧请求了 `Segoe UI Variable`。本机 GDI 将该家族名映射为宋体 `simsun.ttc`，原先给 Web 指定的文件为 `SegUIVar.ttf`。保持 ASS 不变，用 GDI 选中的文件和家族重测这 12 帧，12 帧均与主线完全一致。两组输入的结果都保留。

系统选字时，主线、Windows 插件和独立库在 924 帧中均逐字节一致。此结果限于所测字体、字重、语言、分辨率和排版。

两组保留用例 `holdout` 和 `holdout-variable` 共 204 帧，`scripts` 有 240 帧，`postscript` 有 54 帧，全部与主线一致。这些样例已用于调试。最后一组覆盖静态 CFF1 轮廓和生成的笔画微调样例。动态切换提示掩码或使用不支持的变换时，仍可能按未微调的轮廓绘制。

`typography.py` 默认运行 630 帧。指定 `--group scripts --group postscript` 单独运行另外 294 帧。`--strict-files` 检查相同文件的原生和 Wasm 输出，`--strict-web` 还检查系统选字，后者在本机有上述 12 项失败。`--audit-fonts` 按原版参数查询 GDI 的主字体，校验整个字体文件的 SHA-256，再单独传入该文件和家族名复测 C 与 Wasm。此方法不能确定逐字符回退、集合中的每个子字体或可变轴。程序会列出缺失的字体，不下载或分发系统字体。

`gallery.py` 使用字体报告和可选的固定标签报告生成离线对照页。工具会核验字体与帧哈希，重新渲染原版、独立库和 Node 中的 Wasm。使用 `--audit-fonts` 生成的报告可以在同一帧切换系统选字、指定文件和原版选字。页面支持按文件、字体、文字和差异像素数筛选，点击画面可放大。字体和标签分开统计。命令见英文说明的 Typography survey 一节。

## 源码和许可

压缩包中 `source.zip` 包含对应源码、测试和 SIMDe 头文件。英文说明 `libass-vmod.md` 给出了构建与验证命令。源码中的 `docs/libass-vmod.md` 还链接到各接口声明。构建时可以把 `SIMDE_INCLUDE_DIR` 指向源码内 `third_party/simde` 的绝对路径。`BUILD.txt` 记录构建版本，`SHA256SUMS` 用来校验包内文件。许可证见 `LICENSE` 和 `licenses/`。Web 镜头计算使用了 [AMD AOCL-LibM 的部分多项式系数](https://github.com/amd/aocl-libm-ose/tree/155b5ab00879dd0d4fcf89aa602415ced5546218/src/optimized)，许可声明见 `licenses/AOCL-LibM.txt`。
