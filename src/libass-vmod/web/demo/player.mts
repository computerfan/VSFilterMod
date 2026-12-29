// A minimal typed player. Serve web/ as static files and compile this
// example with TypeScript's NodeNext or Bundler module resolution.
import { createWorkerRenderer, type WorkerOptions } from '../worker.mjs';

export async function attachSubtitles(
  video: HTMLVideoElement, overlay: HTMLCanvasElement,
  script: File, fonts: File[], pictures: File[] = [], onVideo = false,
) {
  async function files(list: File[]): Promise<Record<string, ArrayBuffer>> {
    return Object.fromEntries(await Promise.all(list.map(async file =>
      [file.name, await file.arrayBuffer()] as const)));
  }
  const options: WorkerOptions = {
    script: await script.arrayBuffer(),
    fonts: await files(fonts),
    pictures: await files(pictures),
    gpu: 'auto',
  };
  const subtitles = await createWorkerRenderer(options);
  const stop = subtitles.attach(video, overlay, {
    onVideo,
    onFrame(frame, ms) {
      if (frame.readsVideo && !onVideo)
        console.warn('This subtitle needs video pixels at', ms, 'ms');
    },
    onError(error) { console.error('Subtitle rendering stopped', error); },
  });
  return {
    get info() { return subtitles.info; },
    dispose() {
      stop();
      subtitles.destroy();
      overlay.getContext('2d')?.clearRect(0, 0, overlay.width, overlay.height);
    },
  };
}
