# GPU noise fills in the Windows x64 DLL

[中文说明](noise-backends.zh-CN.md) · [Dense drawings](particle-backends.md)

Install the x64 Release (MOD) `VSFilterMod.dll` with a compatible graphics driver. The DLL automatically tests large, dense noise fills. The CPU still handles layout, rasterization, masks and final blending. Normal use requires no settings or extra executables. An ASS script cannot set a backend or provide shaders.

## Optional diagnostics

Set `$env:VSFILTERMOD_NOISE_TRACE = '1'` in PowerShell and start the host from that window. Try [banner.ass](samples/banner.ass) or the following drawing at 1920 × 1080.

```ass
{\an7\pos(0,0)\bord0\shad0\1noise(900,.12,1,4,.35,1.25,1,0,0,100,0,&HFF5A2E&,&HF65C8B&,&HE04CC8&,&H9D4DFF&,&H3D8AFF&)\p1}m 0 0 l 1920 0 1920 1080 0 1080
```

| `VSFILTERMOD_NOISE_BACKEND` | Behaviour |
| --- | --- |
| `cpu` or an unknown value | CPU only. |
| `auto` or both settings empty or unset | Test Vulkan first, with OpenGL available on demand. Compare against CPU time including transfer and readback. |
| `vulkan` or `opengl` | Try only that GPU interface, even if slower. The same eligibility and initial pixel checks apply. |

An empty or unset noise setting inherits `VSFILTERMOD_GPU_BACKEND`. To turn off noise acceleration, set `$env:VSFILTERMOD_NOISE_BACKEND = 'cpu'` and restart the host from that shell. Win32 always uses the CPU.

## How the choice is made

The CPU draws during initialization. Vulkan requires version 1.1 or newer and `shaderFloat64`. OpenGL uses GLSL 4.30 compute shaders. Both use double precision.

- The fill must qualify for the AVX2 noise path. It must be at least 96 pixels wide, with a scaled noise size of at least 40, `screen` and `type` each set to 0 or 1, one to six octaves and two to eight colour stops. Perspective, a karaoke boundary across the run and unsupported colour treatments keep the work on the CPU.
- The area must have between 131,072 and 4,096 × 2,304 pixels, with each axis at most 8,192. At least 192 of 512 evenly spaced samples must be covered. The filter can reuse an eligible static pattern directly.
- In automatic mode, the filter tries Vulkan first. If initialization fails it immediately tries OpenGL. If a validated Vulkan pass takes less than half the CPU time, it skips the second driver and its two verification draws. A less favourable workload, a rejected Vulkan result or the optional split mode can start OpenGL later. The CPU continues drawing while the second device initializes. A timeout stops the session.
- For each class of area, warp and octave count, the filter tries each active candidate twice. It compares every covered output pixel with the CPU result on these trials. If the first concurrent trial would trigger OpenGL setup or favour the CPU, automatic mode times the second trial with the GPU finishing before the CPU reference starts. The `isolate` trace gives the earlier timings and `verified` gives the new sample. This catches discrepancies on the tested frames. Results can depend on the driver and input.
- For a single device, `auto` requires the best GPU time to beat the best CPU time by more than 10%. Three slow samples can retire a GPU choice. Sustained CPU slowdown can trigger a new comparison after a cooldown.

Setting `$env:VSFILTERMOD_NOISE_SPLIT = '1'` with `auto` also allows the devices to share one fill. This requires at least 524,288 pixels and 96 rows. The filter first checks both paths separately. If their measured speeds are close enough to try sharing the work, the GPU takes the upper rows and the CPU takes the rest, preserving the original coordinates. The boundary follows the measured time per row. Three consecutive attempts that fail to beat the best solo time disable the split for that profile. Leave this option off when decoding already occupies the CPU.

## Diagnostics and fallback

With `VSFILTERMOD_NOISE_TRACE=1` the filter writes to standard error and the Windows debugger. Backend numbers are 0 for CPU, 1 for Vulkan, 2 for OpenGL and 3 for both GPU candidates. A timing field can be zero when no measurement was taken.

| Trace | Meaning |
| --- | --- |
| `launch`, `ready` | Device setup started or completed |
| `probe-gl`, `gl-ready`, `gl-unavailable` | Deferred OpenGL setup started, succeeded or failed |
| `verified`, `selected` | The pixel comparison passed or a backend was chosen |
| `direct` | Vulkan imported the private result buffer. Set `VSFILTERMOD_GPU_STAGING=1` to force an intermediate buffer |
| `render`, `render-probe`, `render-split` | Used device colours alone, with a CPU verification or in a shared fill |
| `slow`, `recheck` | The filter dropped a slow choice or is measuring again |
| `split`, `solo` | The filter started or stopped sharing a fill |
| `unavailable`, `mismatch`, `error`, `fallback` | A device, pixel check or compute request failed |

The filter owns a private buffer of about 36 MiB per active noise session, plus the reference image and driver buffers. Vulkan and OpenGL are loaded independently from the system on the compute thread. A private OpenGL context keeps the host's context untouched.

The renderer polls initialization for up to 10 seconds. A submitted request may wait up to 500 ms. A device error, timeout or failed pixel check discards the result. CPU rendering remains available, though a fatal fault inside a graphics driver can still crash the host. The thread retains its DLL reference and buffers until it exits.

A Vulkan-only session can offer an idle logical device to a new scene for up to 800 ms after releasing scene resources. The trace reports `reuse` and pixel checks run again. OpenGL contexts are private to each session. See [device lifetime](particle-backends.md) for details on cleanup and DLL unload.

## Tests

Run these from the repository root with a matching Windows x64 DLL. Omit `--require-device` to check fallback, or add `--reference <CPU DLL>` to check against a separate build.

```powershell
$dll = 'bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll'
python -X utf8 tests/check_noise_gpu.py $dll --modes default cpu vulkan opengl --require-device
python -X utf8 tests/check_noise_split.py $dll
```

The split test requires a workload and device combination for which the timings trigger a split. See [GPU comparisons](../tests/README.md#gpu-comparisons) for fault injection and host measurements.
