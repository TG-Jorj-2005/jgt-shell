# Third-party notices

JGT Shell links system libraries dynamically (see `DEPENDENCIES.md`). Files copied into this repository are listed here.

## protocols/wlr-layer-shell-unstable-v1.xml

- Upstream: wlr-protocols (`unstable/wlr-layer-shell-unstable-v1.xml`), interface `zwlr_layer_shell_v1` version 5.
- Local source of the copy: the `wayland-protocols-wlr` 0.3.12 crate source, which vendors wlr-protocols unchanged.
- SHA-256: `87e0b9c837aecd6977f76f3c47d73088b7159871f5d979dc1840f6cadb5e2ed8`.
- Licence: HPND-style permission notice, "Copyright © 2017 Drew DeVault", kept in the file's `<copyright>` element. The notice must remain in all copies.
- Use: input to `wayland-scanner` at build time; generated code lives only in the build tree.

## third_party/theme-palettes/

- Content: colour names and values for the curated theme families, extracted from pinned upstream files into `palette-sources.json` (a modified, reformatted derivative). Sources, commits, file hashes and per-source notes: `third_party/theme-palettes/README.md`.
- MIT, with the copyright notice and permission notice retained in `third_party/theme-palettes/licences/`:
  - Catppuccin (`catppuccin/palette`): Copyright (c) 2021 Catppuccin.
  - Nord (`nordtheme/nord`): Copyright (c) 2016-present Sven Greb.
  - Gruvbox (`gruvbox-community/gruvbox`): Copyright (c) 2018 Pavel Pertsev.
  - Dracula and Alucard (`dracula/dracula-theme`): Copyright (c) 2023 Dracula Theme.
  - Rosé Pine (`rose-pine/palette`): Copyright (c) mvllow.
  - Everforest (`sainnhe/everforest`): Copyright (c) 2019 sainnhe.
  - One Dark and One Light (`atom/one-dark-syntax`, `atom/one-light-syntax`): Copyright (c) 2016 GitHub Inc.
  - Kanagawa (`rebelot/kanagawa.nvim`): Copyright (c) 2021 Tommaso Laurenzi.
  - Solarized (`altercation/solarized`): Copyright (c) 2011 Ethan Schoonover.
- Apache-2.0: Tokyo Night (`folke/tokyonight.nvim`). The full licence is at `third_party/theme-palettes/licences/tokyonight-nvim-Apache-2.0.txt`. Upstream has no `NOTICE` file. The JGT file is modified (reformatted) and states so in its `notice` field.
- Use: data input for the built-in themes under `themes/builtin/`. No upstream code is copied or linked.

## third_party/unicode-emoji/

- Content: a filtered derivative of Unicode Character Database 18.0.0 emoji properties and CLDR 49 English and Romanian annotations.
- Licence: Unicode License v3. The UCD and CLDR notices accompany the embedded table.
- Regeneration: [pinned source files and hashes](third_party/unicode-emoji/README.md).
