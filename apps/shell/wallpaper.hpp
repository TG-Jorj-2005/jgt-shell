#pragma once

#include <filesystem>

#include <jgt/engine/draw_list.hpp>
#include <jgt/os/worker_pool.hpp>
#include <jgt/wayland/wayland.hpp>

namespace jgt::shell {

using Pixels = std::vector<std::uint32_t>;

std::uint32_t argb(engine::Color color);
std::optional<std::size_t> wallpaperBytes(wayland::Size size);
Result<Pixels> decodeWallpaper(const std::filesystem::path&, wayland::Size,
                               std::uint32_t background, os::MemoryLedger,
                               os::CancellationToken);

} // namespace jgt::shell
