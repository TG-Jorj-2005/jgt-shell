# Task 2 P4 part A engine handoff

- `SceneRoot` owns the node tree and per-root input, layout, animation and damage.
- `TextShaper` produces logical glyph positions using Pango fallback. `GlyphAtlas`
  owns backend texture pages and pins pages for the duration of a submitted frame.
- Images use an assigned texture ID. Asset decoding and SVG belong to part B.

## Part B image API

- `ImageDecoder::decode` decodes PNG, JPEG or WebP bytes to target-sized,
  premultiplied RGBA8. Worker callers use `load` for files and keep the returned
  `ReservedImage` while the pixels count against the shared memory ledger.
- `TextureCache::request` takes an `ImageRequest` with a path, logical size,
  scale and priority. Keep its request handle until completion. The loop thread
  drives `uploadFrame` with a byte cap, pins textures through frame submission
  and calls `endFrame` afterward. Call `invalidate` after device loss.
- `ImageWidget` and `Icon` request assets during scene emission. A pending or
  failed load leaves the widget empty. Wallpaper uses the raster decoder and
  keeps its one-shot `wl_shm` path.
- `SvgRasterizer::create` selects librsvg or LunaSVG with PlutoVG. Both use the
  same SVG allowlist and enforce 2 MiB, 20,000 elements and 64 levels including
  the root. Local paint fragments are accepted. External references are rejected.
  `rasterize` returns the same RGBA8 format, with a 512 px output side cap
  and a default 100 ms budget.

## Benchmark and gaps

From the repository root, configure with
`cmake -S . -B build/svg-spike -G Ninja -DCMAKE_BUILD_TYPE=Debug -DJGT_BUILD_SVG_SPIKE=ON`,
build with `cmake --build build/svg-spike --target jgt_svg_spike`, and run
`build/svg-spike/jgt_svg_spike`. The opt-in builds both backends.

Each child renders the 20 fixtures at 24, 48 and 96 px. Its peak RSS comes
from VmHWM and its PSS delta spans the fixture pass. Both libraries
are linked in each child, so absolute memory includes their startup residency.
Timing excludes fixture I/O and pipe writes. Fidelity averages the absolute
8-bit channel errors across premultiplied RGBA pixels for each icon and size.

OPEN. Cancellation is cooperative. Native parse and render calls defer
cancellation checks until control returns to the rasterizer. The spike measures
from the cancellation request, issued after a 1 ms delay on a synthetic
18,000-path workload, to rasterizer return. The processing stage is uninstrumented.

OPEN. ADR-0006 backend selection, mixed-workload measurements and dependency
audit remain pending. The SVG subset excludes style sheets, fonts and filters.
