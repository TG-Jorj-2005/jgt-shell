#pragma once

#include <jgt/engine/draw_list.hpp>
#include <jgt/engine/image_decoder.hpp>
#include <jgt/wayland/wayland.hpp>

namespace jgt::shell {

std::uint32_t argb(engine::Color color);
Result<engine::ReservedImage> decodeWallpaper(const std::filesystem::path&, wayland::Size,
    std::uint32_t background, const os::MemoryLedger&, const os::CancellationToken&);

Result<engine::ReservedImage> decodeWallpaper(os::UniqueFd, wayland::Size,
    std::uint32_t background, const os::MemoryLedger&, const os::CancellationToken&);

} // namespace jgt::shell
