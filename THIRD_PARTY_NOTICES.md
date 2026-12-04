# Third-party notices

JGT Shell links system libraries dynamically (see `DEPENDENCIES.md`). Files copied into this repository are listed here.

## protocols/wlr-layer-shell-unstable-v1.xml

- Upstream: wlr-protocols (`unstable/wlr-layer-shell-unstable-v1.xml`), interface `zwlr_layer_shell_v1` version 5.
- Local source of the copy: the `wayland-protocols-wlr` 0.3.12 crate source, which vendors wlr-protocols unchanged.
- SHA-256: `87e0b9c837aecd6977f76f3c47d73088b7159871f5d979dc1840f6cadb5e2ed8`.
- Licence: HPND-style permission notice, "Copyright © 2017 Drew DeVault", kept in the file's `<copyright>` element. The notice must remain in all copies.
- Use: input to `wayland-scanner` at build time; generated code lives only in the build tree.
