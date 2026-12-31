/** Browser, worker and Node bindings for one libass-vmod stream. */
export type Binary = ArrayBuffer | ArrayBufferView;
export type GpuMode = 'off' | 'auto' | 'on';
export interface Options {
  script?: string | Binary;
  fonts?: Record<string, Binary>;
  pictures?: Record<string, Binary>;
  defaultFont?: string;
  gpu?: GpuMode;
  moduleOptions?: {
    locateFile?: (path: string, prefix: string) => string;
    wasmBinary?: Binary;
    printErr?: (message: string) => void;
    print?: (message: string) => void;
  };
}
export interface TrackInfo {
  playResX: number;
  playResY: number;
  /** End of the last retained segment in milliseconds, zero for a header alone. */
  endMs: number;
  /** Includes events expanded from packed lines. */
  eventCount: number;
}
export interface RendererInfo {
  version: string;
  /** This module uses the optional shared-memory build. */
  threaded: boolean;
  /** Prestarted helpers, in addition to the render worker. */
  helpers: number;
  track: TrackInfo | null;
  warning: string;
  gpu: string;
  /** 'light' and 'frames' need the WebGPU of a worker. */
  gpuFeatures: ('blur' | 'be' | 'noise' | 'grid' | 'particles' | 'light' | 'frames')[];
  /** Completed GPU passes since the last GPU selection. */
  passes: number;
  /** GPU jobs retried on the CPU. Excludes small jobs deliberately kept on the CPU. */
  fallbacks: number;
  gpuError: string;
}
export interface Frame {
  width: number;
  height: number;
  /** Borrowed RGBA bytes. Use copy:true to keep them after the next renderer call. */
  data: Uint8ClampedArray;
  /** The right and bottom edges are exclusive. */
  bounds: { left: number; top: number; right: number; bottom: number };
  readsVideo: boolean;
  /** Work completed for this request, including any simulation catch-up. */
  activity: {
    gpuPasses: number;
    /** The GPU has drawn the whole frame, and the picture has stayed there. */
    gpuFrame: boolean;
    /** Metered point steps executed by the host WebAssembly engine on CPU. */
    compiledSteps: number;
    /** Metered point steps executed in WAMR on CPU. */
    interpretedSteps: number;
  };
}
/** Packed overlay. width and height describe the full video. Only pixels
 * inside bounds are present. Each row occupies stride bytes. */
export interface Region extends Frame {
  stride: number;
}
export interface RenderOptions {
  /** Opaque RGBA pixels, or 'cached' to composite on the last uploaded still. */
  background?: Binary | 'cached' | null;
  copy?: boolean;
  premultiplied?: boolean;
}
export interface AttachOptions {
  /** Transfer only the subtitle bounds for transparent overlays. */
  region?: boolean;
  /** Set this to read the video pixels. Cross-origin video requires CORS. */
  onVideo?: boolean;
  /** Applied to the video frame time, also when paused or seeking. */
  offsetMs?: number;
  /** Called after presentation. Paused track changes redraw, except for
   * changes initiated synchronously from inside this callback. */
  /** Actual render timestamp, after rounding media seconds to 100 ns and adding offsetMs. */
  onFrame?: (frame: Frame | Region, timeMs: number) => void;
  onError?: (error: unknown) => void;
}
export type Canvas = HTMLCanvasElement | OffscreenCanvas;
export interface Renderer {
  readonly info: RendererInfo;
  load(script: string | Binary): this;
  addFont(filename: string, bytes: Binary): this;
  addPNG(filename: string, bytes: Binary): this;
  setDefaultFont(family: string): this;
  setVideo(fps?: number, hdr?: number): this;
  /** Take a snapshot of a tightly packed RGBA still, or release the previous snapshot. */
  setBackground(pixels: Binary, width: number, height: number): this;
  setBackground(pixels: null): this;
  push(packet: string | Binary, startMs: number, endMs: number): this;
  discard(throughMs?: number): this;
  setGPU(mode?: GpuMode): this;
  render(timeMs: number, width: number, height: number, options?: RenderOptions): Frame;
  renderRegion(timeMs: number, width: number, height: number, options?: Omit<RenderOptions, 'background'>): Region;
  drawRegion(canvas: Canvas, timeMs: number): Region;
  draw(canvas: Canvas, timeMs: number, video?: CanvasImageSource | null): Frame;
  /** Returns an idempotent function that detaches this particular video. */
  attach(video: HTMLVideoElement, canvas: Canvas, options?: AttachOptions): () => void;
  destroy(): void;
}
export class VmodError extends Error {
  readonly code: number;
  constructor(message: string, code: number);
}
export function createRenderer(options?: Options): Promise<Renderer>;
