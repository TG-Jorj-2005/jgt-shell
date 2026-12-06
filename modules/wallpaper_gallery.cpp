#include <jgt/desktop/wallpaper_gallery.hpp>

#include <algorithm>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>

namespace jgt::desktop {
namespace {

namespace fs = std::filesystem;
constexpr auto maxEncoded = engine::ImageDecoder::encodedLimit;
constexpr std::size_t thumbnailBytes = thumbnailSize.width * thumbnailSize.height * 4;

fs::path trimDirectorySeparator(fs::path path) {
    while (path != path.root_path() && !path.has_filename()) path = path.parent_path();
    return path;
}

Result<os::UniqueFd> openDirectory(const fs::path& path) {
    if (!path.is_absolute() || path.native().contains('\0'))
        return fail(ErrorCode::WALL_002, "Wallpaper directory must be absolute");
    const auto directory = trimDirectorySeparator(path);
    if (directory.filename() == "." || directory.filename() == "..")
        return fail(ErrorCode::WALL_002, "Wallpaper directory is invalid");
    os::UniqueFd fd(::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (!fd) return fail(ErrorCode::WALL_002, "Wallpaper directory unavailable", errno);
    return fd;
}

bool validImageName(const fs::path& name) {
    if (name.empty() || name != name.filename() || name.native().size() > 255 || name.native().contains('\0'))
        return false;
    auto extension = name.extension().string();
    for (auto& ch : extension) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".webp";
}

bool validImageFile(const struct stat& status) {
    return S_ISREG(status.st_mode) && status.st_size > 0 && !std::cmp_greater(status.st_size, maxEncoded);
}

Result<os::UniqueFd> openImage(int dir, const fs::path& name) {
    const auto invalid = [] { return fail(ErrorCode::WALL_001, "Wallpaper selection is invalid"); };
    if (!validImageName(name)) return invalid();
    struct stat status{};
    if (::fstatat(dir, name.c_str(), &status, AT_SYMLINK_NOFOLLOW) != 0 || !validImageFile(status))
        return invalid();
    os::UniqueFd fd(::openat(dir, name.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
    if (!fd || ::fstat(fd.get(), &status) != 0 || !validImageFile(status)) return invalid();
    return fd;
}

std::unique_ptr<engine::Button> control(const engine::TextShaper& shaper, Style style,
                                       std::string text, std::function<void()> activate) {
    auto button = std::make_unique<engine::Button>(std::move(activate));
    button->setStyle(style.button());
    button->setPadding({8, 4, 8, 4});
    auto label = style.label("label");
    label.ellipsize = true;
    button->append(std::make_unique<engine::Label>(shaper, std::move(text), label));
    return button;
}

} // namespace

Result<std::string> wallpaperSelectionName(const fs::path& directory, const fs::path& selection) {
    if (selection.native().size() > 4096 || selection.native().contains('\0'))
        return fail(ErrorCode::WALL_001, "Wallpaper selection is invalid");
    if (selection.is_absolute() && selection.parent_path() != trimDirectorySeparator(directory))
        return fail(ErrorCode::WALL_001, "Wallpaper selection is outside the gallery");
    const auto name = selection.is_absolute() ? selection.filename() : selection;
    if (!validImageName(name)) return fail(ErrorCode::WALL_001, "Wallpaper selection is invalid");
    return name.native();
}

Result<os::UniqueFd> openWallpaper(const fs::path& directory, const fs::path& selection) {
    auto name = wallpaperSelectionName(directory, selection);
    if (!name) return std::unexpected(name.error());
    auto fd = openDirectory(directory);
    if (!fd) return std::unexpected(fd.error());
    return openImage(fd->get(), *name);
}

Result<std::vector<std::string>> scanWallpapers(const fs::path& directory, const os::CancellationToken* stop) {
    auto fd = openDirectory(directory);
    if (!fd) return std::unexpected(fd.error());
    auto* opened = ::fdopendir(fd->get());
    if (!opened) return fail(ErrorCode::WALL_002, "Wallpaper scan unavailable", errno);
    (void)fd->release();
    const auto close = [](DIR* dir) { ::closedir(dir); };
    const std::unique_ptr<DIR, decltype(close)> entries(opened, close);
    std::vector<std::string> result;
    for (std::size_t inspected = 0; inspected < wallpaperScanLimit;) {
        if (stop && stop->stopRequested()) return fail(ErrorCode::WALL_002, "Wallpaper scan cancelled");
        errno = 0;
        const auto* entry = ::readdir(entries.get());
        if (!entry) {
            if (errno) return fail(ErrorCode::WALL_002, "Wallpaper scan failed", errno);
            break;
        }
        const std::string_view name(entry->d_name);
        if (name == "." || name == "..") continue;
        ++inspected;
        struct stat status{};
        if (validImageName(name) &&
            ::fstatat(::dirfd(entries.get()), entry->d_name, &status, AT_SYMLINK_NOFOLLOW) == 0 &&
            validImageFile(status)) result.emplace_back(name);
    }
    std::ranges::sort(result);
    return result;
}

Result<std::string> thumbnailKey(std::string_view contents) {
    auto hash = os::hashContent(contents);
    if (!hash) return std::unexpected(hash.error());
    constexpr std::string_view hex = "0123456789abcdef";
    std::string key;
    key.reserve(64);
    for (const auto byte : *hash) {
        key.push_back(hex[byte >> 4]);
        key.push_back(hex[byte & 15]);
    }
    return key;
}

Result<engine::ReservedImage> wallpaperThumbnail(const fs::path& directory, const std::string& name,
    const os::XdgPaths& paths, const os::MemoryLedger& ledger, const os::CancellationToken& stop) {
    auto fd = openWallpaper(directory, name);
    if (!fd) return std::unexpected(fd.error());
    struct stat status{};
    if (::fstat(fd->get(), &status) != 0 || !validImageFile(status) || stop.stopRequested())
        return fail(ErrorCode::WALL_002, "Wallpaper thumbnail source unavailable");
    const auto size = static_cast<std::size_t>(status.st_size);
    auto source = ledger.reserve(2 * size + 2 + 2 * (64 + thumbnailBytes));
    if (!source) return std::unexpected(source.error());
    auto encoded = os::readFileBounded(fd->get(), size);
    if (!encoded) return std::unexpected(encoded.error());
    auto key = thumbnailKey(*encoded);
    if (!key) return std::unexpected(key.error());
    // 256 fixed-size slots, each verified against the complete hash before reuse.
    fs::path cache;
    if (paths.ensureDir(os::XdgDir::Cache))
        cache = paths.path(os::XdgDir::Cache) / ("wallpaper-thumbnail-v1-" + key->substr(0, 2));
    if (!cache.empty()) {
        auto bytes = os::readFileBounded(cache, key->size() + thumbnailBytes);
        if (bytes && bytes->size() == key->size() + thumbnailBytes && bytes->starts_with(*key)) {
            auto reservation = ledger.reserve(thumbnailBytes);
            if (!reservation) return std::unexpected(reservation.error());
            engine::DecodedImage image{thumbnailSize, std::vector<std::byte>(thumbnailBytes)};
            std::memcpy(image.pixels.data(), bytes->data() + key->size(), thumbnailBytes);
            return engine::ReservedImage{std::move(*reservation), std::move(image)};
        }
    }
    auto image = engine::ImageDecoder::decodeReserved(std::as_bytes(std::span(*encoded)), thumbnailSize, ledger, stop);
    if (image && !cache.empty() && !stop.stopRequested()) {
        key->append(reinterpret_cast<const char*>(image->image.pixels.data()), thumbnailBytes);
        (void)os::atomicWrite(cache, *key);
    }
    return image;
}

std::unique_ptr<engine::Node> wallpaperGallery(const engine::TextShaper& shaper, Style style,
    std::span<const std::string> names, std::span<const engine::TextureId> textures,
    std::function<void(std::string)> select, std::function<void(int)> page,
    std::function<void()> close, bool previous, bool next) {
    using namespace engine;
    auto panel = std::make_unique<Container>();
    panel->setStyle(style.panel());
    auto rows = std::make_unique<Box>(Direction::Column);
    rows->setPadding({8, 8, 8, 8});
    rows->setSpacing(6);
    auto header = std::make_unique<Box>();
    header->setSpacing(6);
    header->append(control(shaper, style, "Close", std::move(close)));
    if (previous) header->append(control(shaper, style, "Previous", [page] { page(-1); }));
    if (next) header->append(control(shaper, style, "Next", [page] { page(1); }));
    rows->append(std::move(header));
    if (names.empty()) rows->append(std::make_unique<Label>(shaper, "No images available", style.label("body")));
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto& name = names[i];
        const bool displayable = validUtf8(name) &&
            std::ranges::none_of(name, [](unsigned char ch) { return ch < 32 || ch == 127; });
        auto tile = control(shaper, style, displayable ? name : "Image", [select, name] { select(name); });
        auto preview = std::make_unique<ImageWidget>(LogicalSize{128, 72});
        if (i < textures.size()) preview->setTexture(textures[i]);
        tile->append(std::move(preview));
        rows->append(std::move(tile));
    }
    panel->append(std::move(rows));
    return panel;
}

} // namespace jgt::desktop
