# Optional GPU noise fills on Windows x64

[中文说明](noise-backends.zh-CN.md)

Windows x64 defaults to automatic selection when the matching helper is installed. The DLL alone uses the CPU. An optional helper can compute the colours for large, dense noise fills on an x64 build. The filter still parses the script, lays out the text, rasterises glyphs, applies masks and composites the result on the CPU. The DLL and the usual build work without the helper or a Vulkan SDK.

## Trying it

In this build, an unset or empty `VSFILTERMOD_NOISE_BACKEND` inherits `VSFILTERMOD_GPU_BACKEND`. Any nonempty per-effect setting takes precedence, including `cpu`. Global `auto` can enable both this helper and the optional [Vulkan particle worker](particle-backends.md). The following details apply only to noise fills.

Put `VSFilterMod.Noise.exe` beside the matching x64 `VSFilterMod.dll`. Use a copy built from the same source. The DLL looks for the executable only in its own directory. An ASS file cannot choose a backend.

For optional diagnostics, open PowerShell in that directory and run the following commands. Then launch the editor, player or test from the same shell so that it inherits the settings.

```powershell
$env:VSFILTERMOD_NOISE_BACKEND = 'auto'
$env:VSFILTERMOD_NOISE_TRACE = '1'
& '.\VSFilterMod.Noise.exe' --probe
```

The probe checks device setup and shaders. To see which backend draws a frame, open [banner.ass](samples/banner.ass) or try this line in a 1920×1080 script and watch the trace.

```ass
{\an7\pos(0,0)\bord0\shad0\1noise(900,.12,1,4,.35,1.25,1,0,0,100,0,&HFF5A2E&,&HF65C8B&,&HE04CC8&,&H9D4DFF&,&H3D8AFF&)\p1}m 0 0 l 1920 0 1920 1080 0 1080
```

| `VSFILTERMOD_NOISE_BACKEND` | Behaviour |
| --- | --- |
| `cpu` or an unknown value | CPU only. The filter starts no helper. |
| `auto` or both settings empty or unset | Compare CPU, Vulkan and OpenGL where available. Include the time to transfer and read back the colours. |
| `vulkan` or `opengl` | Try only that GPU interface, even if slower. The same eligibility and initial pixel checks apply. |

To turn it off, set `$env:VSFILTERMOD_NOISE_BACKEND = 'cpu'` and restart the host from that shell. Win32 always uses the CPU.

## How the choice is made

The CPU draws while the helper starts. Vulkan requires version 1.1 or newer and `shaderFloat64`. OpenGL uses GLSL 4.30 compute shaders. Both use double precision.

- The fill must qualify for the AVX2 noise path. It must be at least 96 pixels wide, with a scaled noise size of at least 40, `screen` and `type` each set to 0 or 1, one to six octaves and two to eight colour stops. Perspective, a karaoke boundary across the run and unsupported colour treatments keep the work on the CPU.
- The area must have between 131,072 and 4,096 × 2,304 pixels, with each axis at most 8,192. At least 192 of 512 evenly spaced samples must be covered. The filter can reuse an eligible static pattern directly.
- For each class of area, warp and octave count, the filter tries each candidate twice. It compares every covered output pixel with the CPU result on these trials. This catches discrepancies on the tested frames. Results can depend on the driver and input.
- For a single device, `auto` requires the best GPU time to beat the best CPU time by more than 10%. Three slow samples can retire a GPU choice. Sustained CPU slowdown can trigger a new comparison after a cooldown.

Setting `$env:VSFILTERMOD_NOISE_SPLIT = '1'` with `auto` also allows the devices to share one fill. This requires at least 524,288 pixels and 96 rows. The filter first checks both paths separately. If their measured speeds are close enough to try sharing the work, the GPU takes the upper rows and the CPU takes the rest, preserving the original coordinates. The boundary follows the measured time per row. Three consecutive attempts that fail to beat the best solo time disable the split for that profile. Leave this option off when decoding already occupies the CPU.

## Diagnostics and fallback

With `VSFILTERMOD_NOISE_TRACE=1` the filter writes to standard error and the Windows debugger. Backend numbers are 0 for CPU, 1 for Vulkan, 2 for OpenGL and 3 for both GPU candidates. A timing field can be zero when no measurement was taken.

| Trace | Meaning |
| --- | --- |
| `launch`, `ready` | The helper started or completed device setup |
| `verified`, `selected` | The pixel comparison passed or a backend was chosen |
| `direct` | Vulkan imported the result mapping. Set `VSFILTERMOD_GPU_STAGING=1` to force an intermediate buffer |
| `render`, `render-probe`, `render-split` | Used device colours alone, with a CPU verification or in a shared fill |
| `slow`, `recheck` | The filter dropped a slow choice or is measuring again |
| `split`, `solo` | The filter started or stopped sharing a fill |
| `unavailable`, `mismatch`, `error`, `fallback` | A device, pixel check or helper request failed |

The helper inherits only the handles for synchronisation, shared memory and checking whether its parent is alive. The request contains numeric parameters and dimensions. The video, font data and subtitle text stay in the host. A shared mapping takes about 36 MiB per active instance, plus space for the reference image and driver buffers. Startup is allowed up to 10 seconds in the background. A submitted request can stall the calling thread for up to 500 ms. On timeout, premature exit, an unexpected reply number, device error or a failed pixel check, the filter discards that result and draws on the CPU.

## Building and testing

Build the x64 Release (MOD) DLL first. For the optional helper, use an x64 Visual Studio 2022 developer PowerShell with `VULKAN_SDK` set. Run these from the repository root.

```powershell
python -X utf8 tools/noise/build.py
$dir = 'bin\x64\VSFilter\Release (MOD)'
$dll = Join-Path $dir 'VSFilterMod.dll'
& (Join-Path $dir 'VSFilterMod.Noise.exe') --probe
python -X utf8 tests/check_noise_gpu.py $dll --cases 32 --require-device
python -X utf8 tests/check_noise_gpu.py $dll --cases 12 --instances 2 --modes auto
python -X utf8 tests/check_noise_fault.py $dll
python -X utf8 tests/check_noise_split.py $dll --cases 24
```

Use `--require-device` to check that a device actually ran. Omit it to exercise fallback without a matching device. The fault test builds a substitute helper in a temporary directory. The split test requires a workload and device for which the timings actually trigger a split. See [GPU comparisons](../tests/README.md#gpu-comparisons) for matched frame measurements and [the test guide](../tests/README.md) for whole-encode measurements.
