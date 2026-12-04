#pragma once

#include <algorithm>
#include <limits>

#include <jgt/wayland/wayland.hpp>

namespace jgt::wayland::detail {

constexpr std::uint32_t bindVersion(std::uint32_t offered, std::uint32_t cap,
                                    std::uint32_t generated) noexcept {
    return std::min({offered, cap, generated});
}

constexpr std::optional<Size> scaledSize(Size logical, std::uint32_t scale120) noexcept {
    if (logical.width <= 0 || logical.height <= 0 || scale120 == 0) {
        return {};
    }
    const auto pixels = [scale120](std::int32_t value) {
        return (static_cast<std::uint64_t>(value) * scale120 + 60) / 120;
    };
    const auto width = pixels(logical.width);
    const auto height = pixels(logical.height);
    if (width == 0 || height == 0 || width > std::numeric_limits<std::int32_t>::max() ||
        height > std::numeric_limits<std::int32_t>::max()) {
        return {};
    }
    return Size{static_cast<std::int32_t>(width), static_cast<std::int32_t>(height)};
}

constexpr bool validKeymapSize(std::uint32_t requested, std::int64_t fileSize) noexcept {
    return requested > 1 && requested <= 1024 * 1024 &&
           fileSize >= static_cast<std::int64_t>(requested);
}

} // namespace jgt::wayland::detail
