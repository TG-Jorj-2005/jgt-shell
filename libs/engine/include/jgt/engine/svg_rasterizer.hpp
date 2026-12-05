#pragma once

#include <memory>
#include <string_view>

#include <jgt/engine/image_decoder.hpp>

namespace jgt::engine {

enum class SvgBackend { Rsvg, LunaSvg };

class SvgRasterizer {
public:
    static constexpr std::size_t encodedLimit = 2 * 1024 * 1024;
    static constexpr int sideLimit = 512;
    static constexpr auto iconBudget = std::chrono::milliseconds(100);

    static Result<std::unique_ptr<SvgRasterizer>> create(SvgBackend);
    static Result<std::unique_ptr<SvgRasterizer>> createDefault();
    virtual ~SvgRasterizer() = default;

    // The deadline covers validation, native parsing, rendering and pixel conversion.
    Result<DecodedImage> rasterize(std::string_view, PhysicalSize,
        const os::CancellationToken* = nullptr,
        core::MonoDuration budget = iconBudget) const;

protected:
    virtual Result<void> render(std::string_view sanitizedSvg, DecodedImage&) const = 0;
};

} // namespace jgt::engine
