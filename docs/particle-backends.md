# Vulkan for dense vector drawings

[中文说明](particle-backends.zh-CN.md) · [Noise fills](noise-backends.md) · [Comparisons](../tests/README.md#gpu-comparisons)

Windows x64 Release (MOD) defaults to automatic selection. Installing a matching helper enables on-demand detection for that effect. The DLL alone uses the CPU. No ASS changes or environment settings are required. Set `VSFILTERMOD_GPU_BACKEND=cpu` before launching the host to opt out unless a per-effect setting overrides it.

## Trying it

Put a matching `VSFilterMod.Particles.exe` beside `VSFilterMod.dll` in a trusted directory. For noise fills you can also include `VSFilterMod.Noise.exe`. For optional diagnostics, open PowerShell there and run these commands, then start a host that loads this DLL from the same shell.

```powershell
& '.\VSFilterMod.Particles.exe' --probe
$env:VSFILTERMOD_GPU_BACKEND = 'auto'
$env:VSFILTERMOD_PARTICLE_TRACE = '1'
```

The probe checks the device and shaders only. Completely exit a running host before restarting it. Settings apply to this shell and its children. Win32 always uses the CPU. Both DLLs also work without the executables.

| Setting | Effect |
|---|---|
| `VSFILTERMOD_GPU_BACKEND` | Default for both effects. Use `cpu`, `auto` or `vulkan`. Unset or empty means auto |
| `VSFILTERMOD_PARTICLE_BACKEND` | Override for drawings. `auto` compares actual times. `vulkan` allows a slower GPU for testing. Other nonempty values mean CPU |
| `VSFILTERMOD_NOISE_BACKEND` | Override for noise, which also supports `opengl`. Global `opengl` only enables noise |
| `VSFILTERMOD_PARTICLE_TRACE=1` | Trace to standard error and the Windows debugger |
| `VSFILTERMOD_GPU_STAGING=1` | Force staging buffers for both Vulkan workers, even when host memory import is available |

To turn off both helpers, set all three backend variables to `cpu` and restart. Each instance reads the settings on the first eligible work.

## What runs where

- The CPU parses ASS, handles text, evaluates timing and projection, caches sharp vector masks at eighth-pixel phases and prepares ordered tile lists. Vulkan computes shutter exposure and Gaussian blur and blends the fill, outline and shadow in order. The CPU also reuses masks for `\motionblur` with plain `\move`, including when the worker is off.
- This path needs multiple cores, AVX2, a 32-bit drawing surface, Vulkan 1.1 and `shaderFloat64`. The usual dynamic drawing constraints still apply. Text, ordinary images, lights and video decoding remain outside this path.
- Each frame selects at most one unbroken run of at least 4,096 eligible drawings, preferring the run with the most moving drawings. Other events break the run. Any shadow in the run gives each event two job slots. Automatic mode requires at least 16,384 motion slots. Selecting Vulkan explicitly keeps all format and safety limits.
- The frame can be up to 4096 × 2304, with up to 131,072 jobs. Tight sharp masks for exposure are at most 16 × 16. The device uses 16, 24 or 32 pixels per row. It allocates only the required rows within a 128 MiB mask budget, sharing a mask between matching shadow and body phases. Horizontal or vertical motion can use analytic integration. Other eligible translations, scale and rotation take up to eight shutter samples. The largest sampled displacement along either axis must be under about three pixels.
- Rare unsupported masks can be computed on the CPU and then composited on the device. If more than 1/24 of slots need that treatment, a mask is too large, a tile is too crowded or a buffer would overflow, the CPU paints the run. Small batches, short clips and drawings without exposure may be faster on the CPU.

## Checking the result

Startup runs in the background while the CPU paints. For each motion, job count and frame area class, the first three requests are checked byte for byte against CPU output. Changing shader or exposure method triggers another check. The automatic choice requires a best GPU time over 10% below the best CPU time, including job preparation, transfers and readback. Otherwise the next 120 eligible runs stay on the CPU. Three successive runs above 1.4 times the CPU baseline suspend GPU use for 90 runs. These checks only cover the tested frames and driver.

| Trace | Meaning |
|---|---|
| `launch`, `ready-direct`, `ready-staged` | Starting, ready with imported memory or ready with staging |
| `verified`, `selected`, `cpu` | Passed a pixel check, selected the GPU or kept the CPU. Check frames display the CPU result |
| `render` | Used GPU output for the run. `exceptions` counts CPU-prepared exceptions. `localKiB` measures worker-local device buffers, excluding driver overhead |
| `unsupported`, `slow` | Ineligible work or a slow device |
| `unavailable`, `fallback`, `allocation`, `mismatch` | Startup, request, allocation or pixel check failure. Discard device output |

Only the sibling executable receives the shared memory, event and parent synchronisation handles. Each active particle worker has a shared mapping of about 57 MiB containing jobs, stamps, tile indices and the output rectangle. **On a nonuniform background, the local worker receives the existing pixels in that rectangle**, which can cover the entire frame. A solid background takes a single colour. No scripts, fonts or paths are sent. No network is needed. Vulkan can import host memory or allocate additional staging buffers. Only the bounding rectangle, aligned outwards to a 16-pixel tile at the top left, is read back.

Startup is observed for up to ten seconds. Waiting for a submitted request can block for up to 500 ms. On timeout, exit, unexpected serial, device error or failed verification the host keeps or recomputes the CPU result. Startup, cache misses and failures can still cause stutter.

## Building and testing

[Build the x64 Release (MOD) DLL](building.md) first. From the source root, use an x64 VS 2022 developer PowerShell with `VULKAN_SDK` set. The worker embeds its SPIR-V and needs no SDK at runtime.

```powershell
python -X utf8 tools/particles/build.py
$dir = 'bin\x64\VSFilter\Release (MOD)'
$dll = Join-Path $dir 'VSFilterMod.dll'
& (Join-Path $dir 'VSFilterMod.Particles.exe') --probe
python -X utf8 tests/check_particle_gpu.py $dll --global-mode --extra 48 --require-device
python -X utf8 tests/check_particle_gpu.py $dll --instances 2 --cases layer crop spin scale --require-device
python -X utf8 tests/check_particle_fault.py $dll
```

Use `--reference <CPU DLL>` for an independent reference with the drawing size and top-edge pivot fixes. The fault test builds a substitute worker in a temporary directory. Omit `--require-device` to exercise fallback without a suitable device.
