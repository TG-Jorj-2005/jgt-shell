#pragma once

#include <jgt/desktop/views.hpp>
#include <jgt/engine/image_decoder.hpp>
#include <jgt/os/atomic_file.hpp>

namespace jgt::desktop {

inline constexpr std::size_t wallpaperScanLimit = 2048;
inline constexpr std::size_t wallpaperPageSize = 4;
inline constexpr engine::PhysicalSize thumbnailSize{128, 72};

Result<std::vector<std::string>> scanWallpapers(const std::filesystem::path& directory,
    const os::CancellationToken* stop = nullptr);
Result<std::string> wallpaperSelectionName(const std::filesystem::path& directory,
    const std::filesystem::path& selection);
Result<os::UniqueFd> openWallpaper(const std::filesystem::path& directory,
    const std::filesystem::path& selection);
Result<std::string> thumbnailKey(std::string_view contents);
Result<engine::ReservedImage> wallpaperThumbnail(const std::filesystem::path& directory,
    const std::string& name, const os::XdgPaths& paths, const os::MemoryLedger& ledger,
    const os::CancellationToken& stop);
std::unique_ptr<engine::Node> wallpaperGallery(const engine::TextShaper&, Style,
    std::span<const std::string> names, std::span<const engine::TextureId> textures,
    std::function<void(std::string)> select, std::function<void(int)> page,
    std::function<void()> close, bool previous, bool next);

} // namespace jgt::desktop
