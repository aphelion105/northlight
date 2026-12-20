# CPU instruction selection

Northlight chooses the widest implemented kernel for each supported workload. The
x86 and x64 D3D9 proxies keep their existing SSE2 minimum. No global compiler
target change, reduced precision, frame skipping or shader quality switch is
required. GPU shaders run on the graphics device. CPU dispatch applies to the
data that Northlight prepares for those shaders.

## Configuration

Set `NORTHLIGHT_CPU_SIMD` before starting the process. The setting is read once
per loaded module. Leave it unset for automatic detection. Use lowercase values.

| Value | Effect |
| --- | --- |
| `auto` | Select the highest usable level exposed by the process. |
| `baseline` | Choose existing SSE2 code on x86/x64, or the portable fallback on ARM64. |
| `sse2`, `ssse3`, `sse4.1`, `avx`, `avx2` | Cap the x86 level. A higher request cannot enable missing CPU or OS support. |
| `neon` | Allow Advanced SIMD in native AArch64 builds of the shared helpers. |

Unknown values and options for another architecture select the baseline.
The limit controls explicit Northlight kernel choices. It does not configure
the game's own code, DXVK, compiler baseline instructions or system libraries.

The D3D9 proxy records its choice in `northlight-renderer.log`. For example,
`CPU SIMD available=avx2 selected=sse2` confirms a baseline run on an AVX2 host.
To compare runs with `scripts/benchmark_gameplay.py`, use the same proxy, scene,
camera, graphics and engine options with `--cpu-simd baseline` and
`--cpu-simd auto`. The harness clears inherited Northlight options. This flag
sets the ceiling explicitly and verifies the startup line in the result.

## Kernel coverage

| Operation | Selection, from preferred to fallback |
| --- | --- |
| M2 constant packing in the 32-bit 12340 client | AVX2 transposes pairs at 8 or more bones. SSE2 handles smaller selections and odd tails. Integer masks quiet signaling NaNs while preserving payloads. |
| Motion of independent sprites in that client | AVX evaluates age and XYZ in four binary64 lanes for at least 24 live IDs without follow motion or a nonzero acceleration cutoff. The pairwise algorithm handles delayed particles, smaller lists and complex motion. It uses VEX-encoded operations on AVX hosts and SSE2 otherwise. Unsupported emitter types stay with the client. |
| Comparing captured float4 registers | For at least 32 registers, AVX or native NEON skips equal 8-register blocks. Byte-exact edges preserve signed zeros and NaN payloads. Two different ends return immediately. Short ranges retain the existing SSE2 or portable scan. |
| Uploading shader constants | AVX from 8 float4 registers with Clang or GCC. Native MSVC keeps its faster library copy. An unpublished M2 upload can fill the packet and the producer's state from the same loads. Separate copies remain available when a packet cannot be extended. Replay caches copy complete 16-byte registers through the same helper. |
| Mesh position bounds | AVX2 from 32 records with at least 12 bytes per stride, then SSE2 or portable code. The last record only needs XYZ. Negative zero, subnormal and nonfinite inputs use the ordered reference where reduction could change the result. |
| FGS2/3 world geometry validation | AVX2 checks eight float fields per vertex and unsigned triangle and material indices. Each contiguous chunk is checked separately. Short chunks and tails use scalar checks. |
| Low fog volume generation | AVX shares each set of 27 Worley features across eight voxels in a cell. The existing four-wide Perlin interpolation and final quantization keep their order. Clang and GCC compile the whole blend loop for the selected target to avoid switching between AVX and legacy SSE within each row. Other CPUs retain SSE2 or portable generation. |
| RGBA/BGRA and BGRX conversion | At 64 bytes or more, AVX2 permutes eight pixels or SSSE3 permutes four. Native NEON permutes four at 16 bytes or more. Existing SSE2 or portable logic handles the remainder. BGRX forces alpha to 255 in the same pass, including padded actor texture rows. |
| Minimum material alpha | AVX2 at 128 bytes or more, native NEON at 64 bytes or more, otherwise the existing SSE2 or portable code. Partial trailing pixels are ignored. |
| Existing x86 mapped reads and streaming position bounds | SSE4.1 when the resource, alignment and access policy already permit streaming reads. Lower levels keep the prior ordinary reads. |

SSSE3 supplies a byte shuffle that SSE3 lacks. SSE3 and SSE4.2 have no separate
kernel here. Fused multiply-add could change the rounding points required by
the client. No path assumes FMA or AVX-512. Width-specific functions stay
behind ordinary pointer/count interfaces. The level test is outside the inner
pixel, bone and particle loops.

## Backend coverage

The fog generator and world geometry decoder are shared by both D3D9
proxies, D3D9On12, the D3D11 add-on, the Vulkan layer and the source-linked
client. Actor textures use the same byte conversion as material uploads.
The position scanner and constant copies apply where a backend consumes
strided XYZ buffers or D3D9 register ranges. The M2 command queue belongs
to the proxy. The helpers do not introduce a D3D9 queue into other backends.

## Architecture notes

- The [Core i9-9900K](https://www.intel.com/content/www/us/en/products/sku/186605/intel-core-i99900k-processor-16m-cache-up-to-5-00-ghz/specifications.html)
  and [Core i7-12700K](https://www.intel.com/content/www/us/en/products/sku/134594/intel-core-i712700k-processor-25m-cache-up-to-5-00-ghz/specifications.html)
  are examples of Intel Core generations with AVX2. [AMD's AOCL guide](https://docs.amd.com/r/en-US/63859-AOCL-performance-tuning-guide/AOCL-LAPACK)
  lists AVX2 and FMA3 from Zen 1. Dispatch uses feature bits, independent of brand.
- Following the [Intel architecture manual](https://cdrdv2-public.intel.com/843827/253665-sdm-vol-1-dec-24.pdf#page=359),
  `cpu_simd.h` checks CPUID leaf 1 for the lower tiers, XSAVE, OSXSAVE and
  AVX before reading XCR0. Both XMM and YMM state must be enabled. AVX2
  additionally requires leaf 7, subleaf 0, EBX bit 5. Clang and GCC use
  per-function targets. Native x64 MSVC uses explicit intrinsics inside
  guarded, out-of-line kernels. No module needs a global AVX compiler flag.
- [Apple silicon](https://developer.apple.com/documentation/kernel/1387446-sysctlbyname/determining_instruction_set_characteristics)
  has native ARM Advanced SIMD (NEON) from M1. ARM intrinsics are compiled only
  into native ARM64 code. The Windows DLL in the macOS package still runs as
  x86 code. [Rosetta's Mac x86-64 support](https://developer.apple.com/documentation/apple-silicon/about-the-rosetta-translation-environment)
  does not specify what a Windows game sees inside a particular compatibility
  stack. Only instructions exposed to that process are eligible.

## Verification

- `python tests/test_cpu_simd.py` runs x86 and x64 kernels in fresh processes
  for nine ceilings. It checks simulated CPUID/XCR0 combinations, unaligned
  buffers, protected page boundaries, odd tails, in-place swizzles and
  register bit patterns and both destinations of mirrored uploads.
  Scene tests compare four complete 64³ fog volumes with the baseline,
  exercise unaligned XYZ records, test nonfinite data and out-of-range
  indices, and check padded BGRA/BGRX rows. Add `--timings` for warm-cache
  medians in nanoseconds per call. The scene tests report both architectures.
  The particle and bone timing fixture runs on x86.
- `python tests/test_particle_quads.py` and
  `python tests/test_glue_lighting_selection.py` compare both automatic and
  baseline modes with client 12340 under `-O0` and `-O2`.
- In-game `--m2-engine-mode step-audit` runs the original and selected motion
  loops on matching data. Its cumulative per-particle timing compares with
  the client and includes both paths in the frame. In auto mode a
  `PARTICLE_SIMD` line compares the two kernels directly on every 31st
  eligible list. Each measurement uses the same freshly copied input and
  alternates the order. The copy is outside the timer. Use a separate normal
  run to measure frame performance.
