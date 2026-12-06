#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cstring>
#include <set>
#include <span>
#include <systemd/sd-bus.h>

#include <jgt/core/token_bucket.hpp>
#include <jgt/services/tray.hpp>
#include "../dbus/properties.hpp"

namespace jgt::services::tray {

using dbus::detail::hasSignature;
using dbus::detail::invalidData;
inline constexpr std::size_t maxItems = 64;
inline constexpr std::size_t maxItemsPerOwner = 8;
inline constexpr std::size_t maxPixmapsPerArray = 4;
inline constexpr std::size_t maxItemPixmapBytes = 2 * maxPixmapsPerArray * 256 * 256 * 4;
inline constexpr std::size_t maxOwnerPixmapBytes = maxItemPixmapBytes;
inline constexpr std::size_t maxTrayPixmapBytes = 16 * 1024 * 1024;
inline constexpr int refreshBurst = 8;
inline constexpr auto refreshRefill = std::chrono::milliseconds(125);
inline constexpr int maxMenuDepth = 8;
inline constexpr std::size_t maxMenuNodes = 500;
inline constexpr unsigned maxPropertyValues = 8192;
inline constexpr auto defaultItemPath = "/StatusNotifierItem";

class OwnerRefreshRate {
public:
    explicit OwnerRefreshRate(core::MonoTime now) noexcept
        : bucket_(refreshBurst, refreshRefill, now), lastUsed_(now) {}

    bool tryConsume(core::MonoTime now) noexcept {
        if (!bucket_.tryConsume(now)) return false;
        lastUsed_ = now;
        return true;
    }

    bool fullyRefilled(core::MonoTime now) const noexcept {
        return now - lastUsed_ >= refreshBurst * refreshRefill;
    }

private:
    core::TokenBucket bucket_;
    core::MonoTime lastUsed_;
};

inline bool validText(std::string_view value) noexcept {
    while (!value.empty()) {
        const auto first = static_cast<unsigned char>(value.front());
        if (first < 0x80) {
            if (first == 0) return false;
            value.remove_prefix(1);
            continue;
        }
        const unsigned length = first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
        if (first < 0xc2 || first > 0xf4 || value.size() < length) return false;
        const auto second = static_cast<unsigned char>(value[1]);
        if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
            (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) return false;
        for (unsigned i = 1; i < length; ++i) {
            if ((static_cast<unsigned char>(value[i]) & 0xc0) != 0x80) return false;
        }
        value.remove_prefix(length);
    }
    return true;
}

inline Result<std::string_view> readText(sd_bus_message* msg, std::size_t max = 256,
                                       char type = 's') noexcept {
    const char* text = nullptr;
    if (sd_bus_message_read_basic(msg, type, &text) <= 0) return invalidData();
    const std::string_view value(text, strnlen(text, max + 1));
    if (value.size() > max || !validText(value)) return invalidData();
    return value;
}

// Display text is cut at a code-point boundary instead of rejected, so one long tooltip or
// label cannot hide an item or its menu. Identifiers and paths stay strict (readText).
inline Result<std::string_view> readDisplayText(sd_bus_message* msg, std::size_t max = 256) noexcept {
    const char* text = nullptr;
    if (sd_bus_message_read_basic(msg, 's', &text) <= 0) return invalidData();
    auto size = strnlen(text, max + 1);
    if (size > max) {
        size = max;
        while (size > 0 && (static_cast<unsigned char>(text[size]) & 0xC0u) == 0x80u) --size;
    }
    const std::string_view value(text, size);
    if (!validText(value)) return invalidData();
    return value;
}

inline bool validName(const std::string& value) noexcept {
    return value.size() <= 255 && value.find('\0') == std::string::npos &&
           sd_bus_service_name_is_valid(value.c_str()) > 0;
}

struct ItemKey {
    std::string name;
    std::string path;
    auto operator<=>(const ItemKey&) const = default;
};

enum class KeySource { Watcher, Registration };

inline Result<ItemKey> itemKey(std::string_view argument, KeySource source = KeySource::Watcher,
                              std::string_view sender = {}) {
    if (argument.size() > 511 || argument.find('\0') != std::string_view::npos) return invalidData();
    const auto slash = argument.find('/');
    ItemKey key;
    if (source == KeySource::Registration && slash == 0) {
        key = {std::string(sender), std::string(argument)};
        if (!key.name.starts_with(':')) return invalidData();
    } else {
        if (source == KeySource::Registration && slash != std::string_view::npos) return invalidData();
        key = {std::string(argument.substr(0, slash)),
               slash == std::string_view::npos ? defaultItemPath : std::string(argument.substr(slash))};
    }
    if (!validName(key.name) || key.path.size() > 256 ||
        sd_bus_object_path_is_valid(key.path.c_str()) <= 0) return invalidData();
    return key;
}

struct PixmapBudget {
    std::size_t remaining = maxItemPixmapBytes;
    bool degraded = false;
};

inline Result<std::optional<TrayPixmap>> pixmap(std::int32_t width, std::int32_t height,
                                              std::span<const std::uint8_t> argb, PixmapBudget& budget) {
    if (width <= 0 || width > 256 || height <= 0 || height > 256 ||
        argb.size() != static_cast<std::size_t>(width * height) * 4) return invalidData();
    if (budget.degraded || argb.size() > budget.remaining) {
        budget.degraded = true;
        return std::nullopt;
    }
    budget.remaining -= argb.size();
    TrayPixmap image{width, height, std::vector<std::uint8_t>(argb.size())};
    for (std::size_t i = 0; i < argb.size(); i += 4) {
        image.rgba[i] = argb[i + 1];
        image.rgba[i + 1] = argb[i + 2];
        image.rgba[i + 2] = argb[i + 3];
        image.rgba[i + 3] = argb[i];
    }
    return std::optional{std::move(image)};
}

inline Result<std::vector<TrayPixmap>> pixmaps(sd_bus_message* msg, PixmapBudget& budget) {
    std::vector<TrayPixmap> images;
    std::size_t count = 0;
    if (sd_bus_message_enter_container(msg, 'a', "(iiay)") <= 0) return invalidData();
    int next;
    while ((next = sd_bus_message_enter_container(msg, 'r', "iiay")) > 0) {
        std::int32_t width{}, height{};
        const void* bytes{};
        std::size_t size{};
        if (++count > maxPixmapsPerArray || sd_bus_message_read(msg, "ii", &width, &height) <= 0 ||
            sd_bus_message_read_array(msg, 'y', &bytes, &size) <= 0 ||
            sd_bus_message_exit_container(msg) < 0) return invalidData();
        auto image = pixmap(width, height, {static_cast<const std::uint8_t*>(bytes), size}, budget);
        if (!image) return invalidData();
        if (*image) images.push_back(std::move(**image));
    }
    if (next < 0 || sd_bus_message_exit_container(msg) < 0) return invalidData();
    return images;
}

inline Result<TrayTooltip> tooltip(sd_bus_message* msg, PixmapBudget& budget) {
    if (sd_bus_message_enter_container(msg, 'r', "sa(iiay)ss") <= 0) return invalidData();
    auto name = readText(msg);
    if (!name) return invalidData();
    auto images = pixmaps(msg, budget);
    if (!images) return invalidData();
    auto title = readDisplayText(msg);
    if (!title) return invalidData();
    auto description = readDisplayText(msg, 1024);
    if (!description || sd_bus_message_exit_container(msg) < 0) return invalidData();
    return TrayTooltip{std::string(*name), std::move(*images), std::string(*title), std::string(*description)};
}

// Unknown properties are unused. Bound their complete values, including nested strings.
inline bool skipValue(sd_bus_message* msg, unsigned& budget, unsigned depth = 0) {
    char type{};
    const char* contents{};
    if (budget == 0 || depth == 12 || sd_bus_message_peek_type(msg, &type, &contents) <= 0) return false;
    --budget;
    if (!contents) {
        // Skipped strings are never retained; sd-bus validated their encoding on receipt.
        if (type == 'h') return false;
        const char types[]{type, '\0'};
        return sd_bus_message_skip(msg, types) > 0;
    }
    if (type == 'a' && std::string_view(contents) == "y") {
        const void* bytes{};
        std::size_t size{};
        return sd_bus_message_read_array(msg, 'y', &bytes, &size) > 0 && size <= 256 * 256 * 4;
    }
    if (sd_bus_message_enter_container(msg, type, contents) <= 0) return false;
    int end;
    while ((end = sd_bus_message_at_end(msg, 0)) == 0) {
        if (!skipValue(msg, budget, depth + 1)) return false;
    }
    return end > 0 && sd_bus_message_exit_container(msg) >= 0;
}

template <class Field, class Read, std::size_t N>
bool readFields(sd_bus_message* msg, const std::array<Field, N>& fields, unsigned& budget, Read read) {
    if (sd_bus_message_enter_container(msg, 'a', "{sv}") <= 0) return false;
    std::bitset<N> seen;
    unsigned count = 0;
    int next;
    while ((next = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
        const auto key = readText(msg, 64);
        if (!key || ++count > 64) return false;
        const auto field = std::ranges::find(fields, *key, &Field::name);
        if (field == fields.end()) {
            if (!skipValue(msg, budget)) return false;
        } else {
            const auto index = static_cast<std::size_t>(field - fields.begin());
            if (seen.test(index) || sd_bus_message_enter_container(msg, 'v', field->signature) <= 0 ||
                !read(*field) || sd_bus_message_exit_container(msg) < 0) return false;
            seen.set(index);
        }
        if (sd_bus_message_exit_container(msg) < 0) return false;
    }
    return next == 0 && sd_bus_message_exit_container(msg) >= 0;
}

inline Result<TrayItem> parseItem(sd_bus_message* msg, std::uint64_t token,
                                 std::size_t pixelLimit = maxItemPixmapBytes) {
    TrayItem item;
    item.token = token;
    PixmapBudget pixels{std::min(pixelLimit, maxItemPixmapBytes)};
    struct Field {
        std::string_view name;
        const char* signature;
        std::string TrayItem::* text = nullptr;
    };
    constexpr std::array fields{
        Field{"Id", "s", &TrayItem::id}, Field{"Category", "s", &TrayItem::category},
        Field{"Status", "s", &TrayItem::status}, Field{"Title", "s", &TrayItem::title},
        Field{"IconName", "s", &TrayItem::iconName}, Field{"AttentionIconName", "s", &TrayItem::attentionIconName},
        Field{"IconThemePath", "s", &TrayItem::iconThemePath}, Field{"Menu", "o", &TrayItem::menuPath},
        Field{"IconPixmap", "a(iiay)"}, Field{"ToolTip", "(sa(iiay)ss)"}, Field{"ItemIsMenu", "b"},
    };
    unsigned budget = maxPropertyValues;
    if (!hasSignature(msg, "a{sv}") || !readFields(msg, fields, budget, [&](const Field& field) {
        if (field.text) {
            auto value = field.text == &TrayItem::title ? readDisplayText(msg)
                : readText(msg, field.text == &TrayItem::iconThemePath ? 1024 : 256, *field.signature);
            if (!value) return false;
            item.*field.text = *value;
        } else if (field.name == "IconPixmap") {
            auto value = pixmaps(msg, pixels);
            if (!value) return false;
            item.pixmaps = std::move(*value);
        } else if (field.name == "ToolTip") {
            auto value = tooltip(msg, pixels);
            if (!value) return false;
            item.tooltip = std::move(*value);
        } else {
            int value{};
            if (sd_bus_message_read(msg, "b", &value) <= 0) return false;
            item.itemIsMenu = value != 0;
        }
        return true;
    })) return invalidData();
    if (pixels.degraded) {
        item.pixmapsDegraded = true;
        item.pixmaps.clear();
        if (item.tooltip) item.tooltip->pixmaps.clear();
    }
    // "/" is the conventional sentinel for an absent menu.
    if (item.menuPath == "/") item.menuPath.clear();
    return item;
}

inline std::size_t pixmapBytes(const TrayItem& item) noexcept {
    std::size_t total = 0;
    for (const auto& image : item.pixmaps) total += image.rgba.size();
    if (item.tooltip) {
        for (const auto& image : item.tooltip->pixmaps) total += image.rgba.size();
    }
    return total;
}

inline bool readMenuNode(sd_bus_message* msg, TrayMenuNode& node, std::set<std::int32_t>& ids,
                         unsigned& budget, int depth) {
    constexpr auto shape = "ia{sv}av";
    if (depth > maxMenuDepth || ids.size() == maxMenuNodes ||
        sd_bus_message_enter_container(msg, 'r', shape) <= 0 ||
        sd_bus_message_read(msg, "i", &node.id) <= 0 || !ids.insert(node.id).second) return false;
    struct Field { std::string_view name; const char* signature; };
    constexpr std::array fields{Field{"label", "s"}, Field{"type", "s"}, Field{"enabled", "b"},
                               Field{"visible", "b"}, Field{"toggle-state", "i"}};
    if (!readFields(msg, fields, budget, [&](const Field& field) {
        if (*field.signature == 's') {
            auto value = field.name == "label" ? readDisplayText(msg) : readText(msg);
            if (!value) return false;
            if (field.name == "label") node.label = *value;
            else node.separator = *value == "separator";
        } else if (*field.signature == 'b') {
            int value{};
            if (sd_bus_message_read(msg, "b", &value) <= 0) return false;
            (field.name == "enabled" ? node.enabled : node.visible) = value != 0;
        } else {
            std::int32_t value{};
            if (sd_bus_message_read(msg, "i", &value) <= 0 || value < -1 || value > 1) return false;
            node.toggleState = value;
        }
        return true;
    }) || sd_bus_message_enter_container(msg, 'a', "v") <= 0) return false;
    int next;
    while ((next = sd_bus_message_enter_container(msg, 'v', "(ia{sv}av)")) > 0) {
        TrayMenuNode child;
        if (!readMenuNode(msg, child, ids, budget, depth + 1) || sd_bus_message_exit_container(msg) < 0) return false;
        node.children.push_back(std::move(child));
    }
    return next == 0 && sd_bus_message_exit_container(msg) >= 0 && sd_bus_message_exit_container(msg) >= 0;
}

inline Result<TrayMenu> parseMenu(sd_bus_message* msg) {
    TrayMenu menu;
    std::set<std::int32_t> ids;
    unsigned budget = maxPropertyValues;
    if (!hasSignature(msg, "u(ia{sv}av)") || sd_bus_message_read(msg, "u", &menu.revision) <= 0 ||
        !readMenuNode(msg, menu.root, ids, budget, 0) || menu.root.id != 0) return invalidData();
    return menu;
}

inline bool validMenuPropertiesUpdate(sd_bus_message* msg) {
    unsigned budget = maxPropertyValues;
    return hasSignature(msg, "a(ia{sv})a(ias)") && skipValue(msg, budget) && skipValue(msg, budget);
}

// dbusmenu revisions are uint32 serials and can wrap on a long-lived provider.
constexpr bool revisionAtLeast(std::uint32_t candidate, std::uint32_t current) noexcept {
    return candidate - current < (std::uint32_t{1} << 31);
}

inline bool clickable(const TrayMenuNode& node, std::int32_t id) noexcept {
    if (!node.visible || !node.enabled || node.separator) return false;
    if (node.id == id) return node.id != 0 && node.children.empty();
    return std::ranges::any_of(node.children, [id](const auto& child) { return clickable(child, id); });
}

} // namespace jgt::services::tray
