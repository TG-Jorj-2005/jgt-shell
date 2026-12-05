#pragma once

#include <filesystem>

#include <jgt/gles/renderer.hpp>
#include <jgt/wayland/wayland.hpp>

namespace jgt::test {

struct GoldenCase {
    bool text;
    int scalePercent;
    std::filesystem::path references;
    std::filesystem::path artifacts;

    wayland::Size size() const noexcept;
};

int runGolden(const GoldenCase&, gles::Renderer&, wayland::LayerSurface&);

} // namespace jgt::test
