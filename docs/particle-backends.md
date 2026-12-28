# Vulkan for dense vector drawings

[中文说明](particle-backends.zh-CN.md) · [Noise fills](noise-backends.md) · [Comparisons](../tests/README.md#gpu-comparisons)

Install the x64 Release (MOD) `VSFilterMod.dll` in the host as usual. A supported graphics driver is enough. The DLL contains the shader code, uses the Windows system loaders on demand and starts no child process. There are no extra executables, runtime SDKs, script changes or required environment settings. Win32 and portable builds retain the CPU path.

Automatic selection only runs for eligible effects. Ordinary dialogue generally stays on the CPU. Graphics calls take place on private threads inside the host. A missing driver, failed initialization, incorrect probe result or a timed-out request falls back to CPU rendering. **A fatal driver crash can still bring down the host.** Set `VSFILTERMOD_GPU_BACKEND=cpu` before launching to opt out, unless a per-effect setting overrides it.

## Settings and diagnostics

For optional diagnostics, launch the editor, player or encoder from the same PowerShell window after setting these variables. Exit any previous instance first.

```powershell
$env:VSFILTERMOD_PARTICLE_TRACE = '1'
$env:VSFILTERMOD_NOISE_TRACE = '1'
```

| Setting | Effect |
|---|---|
| `VSFILTERMOD_GPU_BACKEND` | Default for both effects. Use `cpu`, `auto` or `vulkan`. Unset or empty means auto |
| `VSFILTERMOD_PARTICLE_BACKEND` | Override for drawings. `auto` compares actual times. `vulkan` allows a slower GPU for testing. Other nonempty values mean CPU |
| `VSFILTERMOD_NOISE_BACKEND` | Override for noise, which also supports `opengl`. Global `opengl` only enables noise |
| `VSFILTERMOD_PARTICLE_TRACE=1` | Trace to standard error and the Windows debugger |
| `VSFILTERMOD_GPU_STAGING=1` | Force staging buffers for both Vulkan paths, even when host memory import is available |

To turn off both effects on the GPU, set all three backend variables to `cpu` and restart. Each instance reads the settings on the first eligible work.

## What runs where

- The CPU parses ASS, handles text, evaluates timing and projection, caches sharp vector masks at eighth-pixel phases and prepares ordered tile lists. Vulkan computes shutter exposure and Gaussian blur and blends the fill, outline and shadow in order. The CPU also reuses masks for `\motionblur` with plain `\move`, including on CPU-only systems.
- This path needs multiple cores, AVX2, a 32-bit drawing surface, Vulkan 1.1 and `shaderFloat64`. The usual dynamic drawing constraints still apply. Text, ordinary images, lights and video decoding remain outside this path.
- Each frame selects at most one unbroken run of at least 4,096 eligible drawings, preferring the run with the most moving drawings. Other events break the run. Any shadow in the run gives each event two job slots. Automatic mode requires at least 16,384 motion slots. Selecting Vulkan explicitly keeps all format and safety limits.
- The frame can be up to 4096 × 2304, with up to 131,072 jobs. Tight sharp masks for exposure are at most 16 × 16. The device uses 16, 24 or 32 pixels per row. It allocates only the required rows within a 128 MiB mask budget, sharing a mask between matching shadow and body phases. Horizontal or vertical motion can use analytic integration. Other eligible translations, scale and rotation take up to eight shutter samples. The largest sampled displacement along either axis must be under about three pixels.
- Rare unsupported masks can be computed on the CPU and then composited on the device. If more than 1/24 of slots need that treatment, a mask is too large, a tile is too crowded or a buffer would overflow, the CPU paints the run. Small batches, short clips and drawings without exposure may be faster on the CPU.

## Checking the result

Startup runs in the background while the CPU paints. For each motion, job count and frame area class, the first three requests are checked byte for byte against CPU output. If the first concurrent comparison favours the CPU, automatic mode can time a later check with the GPU finishing before the CPU reference starts. The `isolate` trace gives the earlier timings. The next `verified` record gives the new sample. Changing shader or exposure method triggers another check. The automatic choice requires a best GPU time over 10% below the best CPU time, including job preparation, transfers and readback. Otherwise the next 120 eligible runs stay on the CPU. Three successive runs above 1.4 times the CPU baseline suspend GPU use for 90 runs. These checks only cover the tested frames and driver.

After the GPU has rendered successfully, a single unsupported batch goes to the CPU without discarding the profile. The next eligible batch can use the GPU immediately. Two consecutive misses, or an unsupported batch before the first GPU result, still pause retries for 12 eligible runs.

| Trace | Meaning |
|---|---|
| `launch`, `ready-direct`, `ready-staged` | Starting, ready with imported memory or ready with staging |
| `compile`, `compiled` | A new pipeline is being compiled while the CPU paints, or is now ready |
| `verified`, `selected`, `cpu` | Passed a pixel check, selected the GPU or kept the CPU. Check frames display the CPU result |
| `render` | Used GPU output for the run. `exceptions` counts CPU-prepared exceptions. `localKiB` measures local device buffers, excluding driver overhead |
| `unsupported`, `slow` | Ineligible work or a slow device |
| `unavailable`, `fallback`, `allocation`, `mismatch` | Startup, request, allocation or pixel check failure. Discard device output |

The plugin prefers compatible discrete Vulkan devices and can try other adapters if device creation fails. It selects by device capabilities. A driver with no host memory import can use staging buffers. Each active drawing session allocates about 57 MiB of private host storage for jobs, masks, tile lists and output. A uniform background needs only one colour. Otherwise the device receives the existing pixels in the affected area. Only the bounding rectangle, aligned outwards to a 16-pixel tile at the top left, is read back.

Initialization and new shader variants are prepared in the background. The renderer checks startup for up to 10 seconds. A submitted draw can stall the caller for up to 500 ms. Closing a scene signals its compute thread without waiting on the driver. The thread holds a DLL reference and its own buffers until it finishes, so a permanently hung driver can retain them until process exit. While a timed-out driver call is still outstanding, new scenes skip the same compute path.

When an editor quickly reopens a script, `reuse` indicates that the Vulkan logical device was reused. The worker releases scene buffers and pipelines first. It then offers the idle device to one new scene with the same effect and transfer settings for up to 800 ms. Each effect can retain one idle device per DLL. The new scene checks pixels and timings again. This grace period runs in the background and may delay actual DLL unload. If two closed sessions for the same effect are still cleaning up driver resources, further sessions fall back to CPU.

## Building and testing

[Build the x64 Release (MOD) DLL](building.md). The solution embeds the checked-in shader resources. Run these commands from the repository root on a supported GPU.

```powershell
$dll = 'bin\x64\VSFilter\Release (MOD)\VSFilterMod.dll'
python -X utf8 tests/check_single_dll.py $dll --require-device
python -X utf8 tests/check_particle_gpu.py $dll --mode default --count 25000 --cases plain scale small still --require-device
python -X utf8 tests/check_particle_gpu.py $dll --instances 2 --cases layer crop spin scale --require-device
```

Use `--reference <CPU DLL>` to compare with an independent build. Omit `--require-device` to exercise CPU fallback. See the [test guide](../tests/README.md#gpu-comparisons) for failure injection and the [build guide](building.md#compute-resources) to regenerate shader resources.
