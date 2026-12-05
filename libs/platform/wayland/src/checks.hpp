#pragma once

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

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

// A feedback cycle publishes exactly one native dev_t, and only on done.
class DmabufMainDevice {
public:
    void receive(const void* data, std::size_t size) noexcept {
        if (!received_ && data && size == sizeof(dev_t)) {
            std::memcpy(&pending_.emplace(), data, size);
        } else {
            pending_.reset();
        }
        received_ = true;
    }

    void done() noexcept {
        current_ = std::exchange(pending_, std::nullopt);
        received_ = false;
    }

    std::optional<dev_t> current() const noexcept { return current_; }

private:
    bool received_ = false;
    std::optional<dev_t> pending_;
    std::optional<dev_t> current_;
};

} // namespace jgt::wayland::detail
