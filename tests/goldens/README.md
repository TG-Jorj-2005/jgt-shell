# GLES full-repaint goldens

Run from the repository root with the configured Debug build and private headless Sway.

```sh
JGT_UPDATE_GOLDENS=1 ctest --test-dir build/debug -L golden -V
ctest --test-dir build/debug -L golden --output-on-failure
```

Review the four generated PNGs and the two text `.fonts` sidecars before checking them in.
Geometry and text variants render at 100% and 150% using Mesa llvmpipe. Text variants
add the Unicode corpus to the geometry scene. A missing font family or a different
Fontconfig match skips the corresponding text case. Each sidecar records the family,
style, PostScript name, face index and font version for each corpus sample.
The mixed line uses the same Latin and Arabic families.

The comparison allows a difference of three values per RGBA channel and up to 16
pixels above that tolerance. Failures save actual and diff PNGs in
`build/debug/tests/integration/golden-artifacts/`. Magenta marks pixels above tolerance.
