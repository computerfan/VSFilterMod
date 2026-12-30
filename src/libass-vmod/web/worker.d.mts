import type { AttachOptions, Binary, Canvas, Frame, GpuMode, Options, Region,
              RendererInfo, RenderOptions } from './libass-vmod.mjs';

export { VmodError } from './libass-vmod.mjs';

/** 'auto' selects WebGPU or WebGL 2 for large repeated edge blurs and
 * keeps smaller jobs on the CPU. 'webgpu' requests all supported passes.
 * WebGPU needs a secure context and JSPI. Check info.gpu and info.passes. */
export type WorkerGpuMode = GpuMode | 'webgpu';
export interface WorkerRenderOptions extends Pick<RenderOptions, 'premultiplied'> {
  /** 'cached' uses the last explicitly uploaded still, never a video frame. */
  background?: Binary | 'cached' | null;
}
export interface WorkerOptions extends Omit<Options, 'moduleOptions' | 'gpu'> {
  gpu?: WorkerGpuMode;
  /** Defaults to render-worker.mjs next to this module. A hosted SDK can
   * also provide parallel/render-worker.mjs for cross-origin isolated pages. */
  workerURL?: URL | string;
  /** A custom workerURL may point to a self-contained classic bundle. */
  workerType?: 'classic' | 'module';
  /** Defaults to ass-vmod.wasm next to the worker's Emscripten module. */
  wasmURL?: URL | string;
  wasmBinary?: Binary;
}

export interface WorkerRenderer {
  /** Snapshot from the last successful request. */
  readonly info: RendererInfo;
  load(script: string | Binary): Promise<this>;
  addFont(filename: string, bytes: Binary): Promise<this>;
  addPNG(filename: string, bytes: Binary): Promise<this>;
  setDefaultFont(family: string): Promise<this>;
  setVideo(fps?: number, hdr?: number): Promise<this>;
  push(packet: string | Binary, startMs: number, endMs: number): Promise<this>;
  discard(throughMs?: number): Promise<this>;
  setGPU(mode?: WorkerGpuMode): Promise<this>;
  /** Snapshot a tightly packed RGBA still. Passing null releases it. */
  setBackground(pixels: Binary, width: number, height: number): Promise<this>;
  setBackground(pixels: null): Promise<this>;
  /** Returned frames are owned by the caller. No copy flag is necessary. */
  render(timeMs: number, width: number, height: number, options?: WorkerRenderOptions): Promise<Frame>;
  renderRegion(timeMs: number, width: number, height: number, options?: Pick<RenderOptions, 'premultiplied'>): Promise<Region>;
  /** Display path on the transferred canvas, independent of effect passes. */
  readonly presentation: 'webgpu' | '2d' | 'webgl2' | null;
  /** Transfer an unused drawing surface to this worker. Passing null
   * releases the surface. It cannot restore control of the HTML canvas.
   * true requests WebGL 2 with 2D fallback. 'webgpu' explicitly requests
   * direct WebGPU presentation, independent of effect acceleration.
   * It requires a fresh canvas and rejects if unavailable. */
  setCanvas(canvas: OffscreenCanvas | null, options?: { accelerated?: boolean | 'webgpu' }): Promise<this>;
  /** Present on the transferred canvas in request order. No pixels cross
   * back. The default is a transparent overlay. A background draws the
   * whole frame. This does not cancel earlier requests on a seek. */
  present(timeMs: number, width: number, height: number,
          options?: Pick<WorkerRenderOptions, 'background'>): Promise<Omit<Frame, 'data'> & { stride?: number }>;
  draw(canvas: Canvas, timeMs: number, video?: ImageBitmapSource | null): Promise<Frame>;
  drawRegion(canvas: Canvas, timeMs: number): Promise<Region>;
  /** Transparent overlays default to region:true. Pass region:false for full RGBA callbacks. */
  attach(video: HTMLVideoElement, canvas: Canvas, options?: AttachOptions): () => void;
  destroy(): void;
}

export function createWorkerRenderer(options?: WorkerOptions): Promise<WorkerRenderer>;
