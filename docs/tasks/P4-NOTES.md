# Task 2 P4 part A engine handoff

- `SceneRoot` owns the node tree and per-root input, layout, animation and damage.
- `TextShaper` produces logical glyph positions using Pango fallback. `GlyphAtlas`
  owns backend texture pages and pins pages for the duration of a submitted frame.
- Images use an assigned texture ID. Asset decoding and SVG belong to part B.
