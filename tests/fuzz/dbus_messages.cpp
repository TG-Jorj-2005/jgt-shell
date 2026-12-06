// Structure-aware fuzzing of every reader that decodes session- or system-bus payloads from
// other processes: generic property maps and PropertiesChanged (power, NetworkManager, BlueZ),
// BlueZ GetManagedObjects, MPRIS properties and metadata, Notify, and StatusNotifierItem and
// dbusmenu replies.
//
// sd-bus has no public API that parses raw wire bytes, so the harness builds a real sealed
// message from the input instead: the bytes choose a target, then drive a generator that writes
// the target's expected signature (or, for one input in eight, a random signature), with
// variant contents, dictionary keys, string lengths, array sizes and numbers all chosen by the
// input. Each reader runs on the sealed message, and every accepted result is checked against
// the bounds the service promises its consumers.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>

#include <systemd/sd-bus.h>

#include "bluetooth/bluetooth_values.hpp"
#include "dbus/properties.hpp"
#include "fuzz_support.hpp"
#include "media/media_wire.hpp"
#include "network/network_values.hpp"
#include "notifications/wire.hpp"
#include "tray/tray_values.hpp"

namespace {

using namespace jgt::services;

class Source {
public:
    Source(const std::uint8_t* data, std::size_t size) : data_(data), size_(size) {}

    unsigned byte() noexcept { return offset_ < size_ ? data_[offset_++] : 0U; }
    bool chance(unsigned outOf) noexcept { return byte() % outOf == 0; }
    template <class T>
    T number() noexcept {
        T value{};
        std::array<std::uint8_t, sizeof(T)> bytes{};
        for (auto& b : bytes) {
            b = static_cast<std::uint8_t>(byte());
        }
        std::memcpy(&value, bytes.data(), sizeof(T));
        return value;
    }
    bool exhausted() const noexcept { return offset_ >= size_; }

private:
    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t offset_ = 0;
};

// A key with the signature its reader expects. Half of the {sv} entries use one, so that
// well-typed values reach the semantic checks behind each reader's signature check.
struct Hint {
    std::string_view key;
    std::string_view signature;
};

struct Context {
    std::vector<std::string_view> keys;
    std::vector<Hint> hints;
    // Top-level strings (an interface name, for example) drawn from this list when set.
    std::vector<std::string_view> topStrings;
};

const std::vector<std::string_view> propertyKeys{
    "State", "Connectivity", "WirelessEnabled", "WirelessHardwareEnabled", "NetworkingEnabled",
    "Interface", "DeviceType", "Type", "Id", "Ssid", "Strength", "Flags", "WpaFlags", "RsnFlags",
    "Alias", "Powered", "Discovering", "Pairable", "Adapter", "Icon", "Connected", "Paired",
    "Trusted", "Percentage", "org.bluez.Adapter1", "org.bluez.Device1", "org.bluez.Battery1",
    "Identity", "DesktopEntry", "PlaybackStatus", "LoopStatus", "Shuffle", "Volume", "Rate",
    "CanPlay", "CanPause", "CanGoNext", "CanGoPrevious", "CanSeek", "CanControl", "Metadata",
    "mpris:trackid", "xesam:title", "xesam:artist", "xesam:album", "mpris:length", "mpris:artUrl",
    "urgency", "category", "desktop-entry", "image-data", "image_data", "icon_data", "resident",
    "transient", "x", "y", "Category", "Status", "Title", "IconName", "AttentionIconName",
    "IconThemePath", "Menu", "IconPixmap", "ToolTip", "ItemIsMenu", "label", "type", "enabled",
    "visible", "toggle-state", "children-display", "separator", "Profile", "Profiles",
    "ActiveProfile", "OnBattery", "IsPresent", "TimeToEmpty", "TimeToFull",
};

// Values the readers compare against, used for one string value in eight.
constexpr std::array<std::string_view, 12> stringValues{
    "Playing", "Paused", "Stopped", "None", "Track", "Playlist", "separator", "standard",
    "power-saver", "balanced", "performance", "org.jgt.Fuzz"};

const std::vector<std::string_view> variantTypes{
    "s", "b", "u", "i", "x", "t", "d", "y", "n", "q", "o", "g", "as", "ao", "ay", "a{sv}", "aa{sv}",
    "(iiay)", "a(iiay)", "(sa(iiay)ss)", "(ia{sv}av)", "(iiibiiay)", "v", "a{sa{sv}}",
};

// Mirrors of the UPower and power-profiles-daemon schemas, which are internal to power.cpp.
const dbus::PropertySchema upowerSchema{
    {"OnBattery", dbus::PropertyType::Boolean}, {"IsPresent", dbus::PropertyType::Boolean},
    {"Type", dbus::PropertyType::UInt32}, {"State", dbus::PropertyType::UInt32},
    {"Percentage", dbus::PropertyType::Double}, {"TimeToEmpty", dbus::PropertyType::Int64},
    {"TimeToFull", dbus::PropertyType::Int64}};
const dbus::PropertySchema profilesSchema{
    {"ActiveProfile", dbus::PropertyType::String}, {"Profiles", dbus::PropertyType::Profiles}};
const dbus::PropertySchema pathsSchema{
    {"Devices", dbus::PropertyType::Paths}, {"ActiveConnection", dbus::PropertyType::Path}};

const dbus::PropertySchema& schema(unsigned which) {
    static const std::array<const dbus::PropertySchema*, 10> schemas{
        &network_detail::managerSchema, &network_detail::deviceSchema, &network_detail::connectionSchema,
        &network_detail::apSchema, &bluetooth_detail::adapterSchema, &bluetooth_detail::deviceSchema,
        &bluetooth_detail::batterySchema, &upowerSchema, &profilesSchema, &pathsSchema};
    return *schemas[which % schemas.size()];
}

std::string_view signatureOf(dbus::PropertyType type) {
    using P = dbus::PropertyType;
    switch (type) {
    case P::Boolean: return "b";
    case P::UInt32: return "u";
    case P::Int64: return "x";
    case P::Double: return "d";
    case P::String: return "s";
    case P::Profiles: return "aa{sv}";
    case P::Path: return "o";
    case P::Paths: return "ao";
    case P::Byte: return "y";
    case P::Bytes: return "ay";
    }
    return "v";
}

void addSchema(Context& context, const dbus::PropertySchema& properties) {
    for (const auto& [name, type] : properties) {
        context.hints.push_back({name, signatureOf(type)});
    }
}

constexpr unsigned readerCount = 10;
constexpr std::array<const char*, readerCount> signatures{
    "a{sv}",            // 0 generic property map
    "sa{sv}as",         // 1 PropertiesChanged
    "a{oa{sa{sv}}}",    // 2 BlueZ managed objects
    "a{sv}as",          // 3 MPRIS changes
    "a{sv}",            // 4 MPRIS metadata
    "susssasa{sv}i",    // 5 Notify
    "a{sv}",            // 6 StatusNotifierItem GetAll
    "u(ia{sv}av)",      // 7 dbusmenu GetLayout
    "a(ia{sv})a(ias)",  // 8 dbusmenu ItemsPropertiesUpdated
    "ao",               // 9 NetworkManager GetDevices
};

Context context(unsigned reader, unsigned variant) {
    Context result{propertyKeys, {}, {}};
    switch (reader) {
    case 0:
        addSchema(result, schema(variant));
        result.hints.push_back({"Profile", "s"});
        break;
    case 1:
        addSchema(result, schema(variant));
        result.topStrings = {"org.jgt.Fuzz"};
        break;
    case 2:
        result.keys = {"org.bluez.Adapter1", "org.bluez.Device1", "org.bluez.Battery1", "org.freedesktop.DBus.Properties"};
        addSchema(result, bluetooth_detail::adapterSchema);
        addSchema(result, bluetooth_detail::deviceSchema);
        addSchema(result, bluetooth_detail::batterySchema);
        break;
    case 3:
    case 4:
        for (const auto& property : media_detail::fields) {
            result.hints.push_back({property.name, property.signature});
        }
        for (const auto& key : media_detail::metadataKeys) {
            result.hints.push_back({key.name, key.signature});
        }
        break;
    case 5:
        result.hints = {{"urgency", "y"}, {"category", "s"}, {"desktop-entry", "s"}, {"image-data", "(iiibiiay)"},
                        {"image_data", "(iiibiiay)"}, {"icon_data", "(iiibiiay)"}, {"resident", "b"},
                        {"transient", "b"}, {"suppress-sound", "b"}, {"x", "i"}, {"y", "i"}, {"image-path", "s"}};
        break;
    case 6:
        result.hints = {{"Id", "s"}, {"Category", "s"}, {"Status", "s"}, {"Title", "s"}, {"IconName", "s"},
                        {"AttentionIconName", "s"}, {"IconThemePath", "s"}, {"Menu", "o"},
                        {"IconPixmap", "a(iiay)"}, {"ToolTip", "(sa(iiay)ss)"}, {"ItemIsMenu", "b"}};
        break;
    default:
        result.hints = {{"label", "s"}, {"type", "s"}, {"enabled", "b"}, {"visible", "b"},
                        {"toggle-state", "i"}, {"children-display", "s"}, {"icon-name", "s"}};
    }
    return result;
}

constexpr unsigned maxDepth = 10;
constexpr std::array<std::string_view, 12> alphabet{
    "a", "Z", "0", " ", "<", "&", "\n", "\xC4\x83", "\xE2\x82\xAC", "\xF0\x9F\x98\x80", ";", "/"};
constexpr std::array<std::string_view, 10> segments{
    "org", "mpris", "MediaPlayer2", "track", "1", "StatusNotifierItem", "Devices", "hci0", "dev_AA_BB", "_"};

// Returns the length of the complete type that starts at signature[0].
std::size_t completeType(std::string_view signature) {
    if (signature.empty()) {
        return 0;
    }
    if (signature[0] == 'a') {
        const auto element = completeType(signature.substr(1));
        return element == 0 ? 0 : 1 + element;
    }
    if (signature[0] == '(' || signature[0] == '{') {
        const char close = signature[0] == '(' ? ')' : '}';
        std::size_t at = 1;
        while (at < signature.size() && signature[at] != close) {
            const auto inner = completeType(signature.substr(at));
            if (inner == 0) {
                return 0;
            }
            at += inner;
        }
        return at < signature.size() ? at + 1 : 0;
    }
    return 1;
}

std::string randomType(Source& source, unsigned depth) {
    static constexpr std::string_view basic = "ybnqiuxtdsogv";
    const auto choice = source.byte() % (depth >= 4 ? 13U : 17U);
    if (choice < 13) {
        return std::string(1, basic[choice]);
    }
    if (choice == 13) {
        return "a" + randomType(source, depth + 1);
    }
    if (choice == 14) {
        return "a{" + std::string(1, "sou"[source.byte() % 3]) + randomType(source, depth + 1) + "}";
    }
    std::string fields = "(";
    const auto count = 1 + source.byte() % 3;
    for (unsigned i = 0; i < count; ++i) {
        fields += randomType(source, depth + 1);
    }
    return fields + ")";
}

enum class Role { Value, Key, Top };

std::string text(Source& source, const Context& context, Role role) {
    if (role == Role::Top && !context.topStrings.empty() && !source.chance(4)) {
        return std::string(context.topStrings[source.byte() % context.topStrings.size()]);
    }
    if (role == Role::Key && !source.chance(4)) {
        return std::string(context.keys[source.byte() % context.keys.size()]);
    }
    if (role != Role::Key && source.chance(8)) {
        return std::string(stringValues[source.byte() % stringValues.size()]);
    }
    std::string value;
    const auto length = source.byte() % 24;
    for (unsigned i = 0; i < length; ++i) {
        value += alphabet[source.byte() % alphabet.size()];
    }
    // Long values exercise truncation at code-point boundaries and the hard byte limits.
    if (role != Role::Key && source.chance(16)) {
        const std::size_t repeat = 64U + source.number<std::uint16_t>() % 70000U;
        const std::string unit = value.empty() ? std::string("\xC4\x83") : value;
        while (value.size() < repeat) {
            value += unit;
        }
    }
    return value;
}

std::string path(Source& source) {
    std::string value;
    // Valid object paths on both sides of the readers' 256-byte limit.
    if (source.chance(8)) {
        const std::size_t length = 192U + source.byte() % 129U;
        while (value.size() < length) {
            value += '/';
            value.append(1U + std::min<std::size_t>(source.byte() % 48U, length - value.size()), 'p');
        }
        return value;
    }
    const auto depth = source.byte() % 5;
    for (unsigned i = 0; i < depth; ++i) {
        value += '/';
        value += segments[source.byte() % segments.size()];
    }
    return value.empty() ? "/" : value;
}

bool append(sd_bus_message* message, std::string_view type, Source& source, const Context& context,
            unsigned depth, Role role = Role::Value);

bool appendVariant(sd_bus_message* message, std::string_view inner, Source& source, const Context& context,
                   unsigned depth) {
    const std::string contents(inner);
    return sd_bus_message_open_container(message, 'v', contents.c_str()) >= 0 &&
        append(message, inner, source, context, depth + 1) &&
        sd_bus_message_close_container(message) >= 0;
}

bool appendEntry(sd_bus_message* message, std::string_view inner, Source& source, const Context& context,
                 unsigned depth) {
    const std::string contents(inner);
    if (sd_bus_message_open_container(message, 'e', contents.c_str()) < 0) {
        return false;
    }
    bool written;
    if (inner == "sv" && !context.hints.empty() && source.chance(2)) {
        const auto& hint = context.hints[source.byte() % context.hints.size()];
        const std::string key(hint.key);
        written = sd_bus_message_append_basic(message, 's', key.c_str()) >= 0 &&
            appendVariant(message, hint.signature, source, context, depth);
    } else {
        const auto keyLength = completeType(inner);
        written = append(message, inner.substr(0, keyLength), source, context, depth + 1, Role::Key) &&
            append(message, inner.substr(keyLength), source, context, depth + 1);
    }
    return written && sd_bus_message_close_container(message) >= 0;
}

bool appendArray(sd_bus_message* message, std::string_view element, Source& source, const Context& context,
                 unsigned depth) {
    const std::string contents(element);
    if (sd_bus_message_open_container(message, 'a', contents.c_str()) < 0) {
        return false;
    }
    std::size_t count = source.byte() % 5;
    if (source.chance(32)) {
        count = 60 + source.byte() % 200; // around the 64-, 128- and 256-entry caps
    }
    if (element == "y") {
        count = source.chance(2) ? source.number<std::uint16_t>() % 600 : count;
    }
    if (depth >= maxDepth) {
        count = 0;
    }
    for (std::size_t i = 0; i < count && !source.exhausted(); ++i) {
        const bool written = element.front() == '{'
            ? appendEntry(message, element.substr(1, element.size() - 2), source, context, depth)
            : append(message, element, source, context, depth + 1, element == "s" ? Role::Key : Role::Value);
        if (!written) {
            return false;
        }
    }
    return sd_bus_message_close_container(message) >= 0;
}

std::vector<std::uint8_t> bytes(Source& source, std::size_t size) {
    std::vector<std::uint8_t> result(size);
    for (auto& b : result) {
        b = static_cast<std::uint8_t>(source.byte());
    }
    // One input in four gets a size that disagrees with the header.
    if (source.chance(4)) {
        result.resize(source.chance(2) || result.empty() ? result.size() + 1 : result.size() - 1);
    }
    return result;
}

bool appendPixmap(sd_bus_message* message, Source& source) {
    const auto width = static_cast<std::int32_t>(source.byte() % 9);
    const auto height = static_cast<std::int32_t>(source.byte() % 9);
    const auto rgba = bytes(source, static_cast<std::size_t>(width * height * 4));
    return sd_bus_message_open_container(message, 'r', "iiay") >= 0 &&
        sd_bus_message_append(message, "ii", width, height) >= 0 &&
        sd_bus_message_append_array(message, 'y', rgba.data(), rgba.size()) >= 0 &&
        sd_bus_message_close_container(message) >= 0;
}

bool appendImage(sd_bus_message* message, Source& source) {
    // Notification image-data: width, height, rowstride, has_alpha, bits_per_sample, channels, data.
    const auto width = static_cast<std::int32_t>(source.byte() % 17);
    const auto height = static_cast<std::int32_t>(source.byte() % 17);
    const int alpha = source.chance(2);
    const std::int32_t channels = alpha ? 4 : 3;
    const auto padding = static_cast<std::int32_t>(source.byte() % 4);
    const std::int32_t rowstride = width * channels + padding;
    const std::int32_t bits = source.chance(8) ? static_cast<std::int32_t>(source.byte()) : 8;
    const auto data = bytes(source, static_cast<std::size_t>(rowstride * height));
    return sd_bus_message_open_container(message, 'r', "iiibiiay") >= 0 &&
        sd_bus_message_append(message, "iiibii", width, height, rowstride, alpha, bits, channels) >= 0 &&
        sd_bus_message_append_array(message, 'y', data.data(), data.size()) >= 0 &&
        sd_bus_message_close_container(message) >= 0;
}

bool append(sd_bus_message* message, std::string_view type, Source& source, const Context& context,
            unsigned depth, Role role) {
    switch (type.front()) {
    case 'y': { const auto v = static_cast<std::uint8_t>(source.byte()); return sd_bus_message_append_basic(message, 'y', &v) >= 0; }
    case 'b': { const int v = source.byte() % 3 == 0; return sd_bus_message_append_basic(message, 'b', &v) >= 0; }
    case 'n': { const auto v = source.number<std::int16_t>(); return sd_bus_message_append_basic(message, 'n', &v) >= 0; }
    case 'q': { const auto v = source.number<std::uint16_t>(); return sd_bus_message_append_basic(message, 'q', &v) >= 0; }
    case 'i': {
        // Small values reach the semantic checks (menu ids, toggle states, coordinates) more often.
        const auto v = source.chance(2) ? static_cast<std::int32_t>(source.byte() % 5) - 1 : source.number<std::int32_t>();
        return sd_bus_message_append_basic(message, 'i', &v) >= 0;
    }
    case 'u': {
        const auto v = source.chance(2) ? std::uint32_t{source.byte()} : source.number<std::uint32_t>();
        return sd_bus_message_append_basic(message, 'u', &v) >= 0;
    }
    case 'x': { const auto v = source.number<std::int64_t>(); return sd_bus_message_append_basic(message, 'x', &v) >= 0; }
    case 't': { const auto v = source.number<std::uint64_t>(); return sd_bus_message_append_basic(message, 't', &v) >= 0; }
    case 'd': {
        const auto v = source.chance(2) ? static_cast<double>(source.byte()) / 100.0 : source.number<double>();
        return sd_bus_message_append_basic(message, 'd', &v) >= 0;
    }
    case 's': {
        const auto v = text(source, context, depth == 0 ? Role::Top : role);
        return sd_bus_message_append_basic(message, 's', v.c_str()) >= 0;
    }
    case 'o': { const auto v = path(source); return sd_bus_message_append_basic(message, 'o', v.c_str()) >= 0; }
    case 'g': {
        const auto v = randomType(source, 2);
        return sd_bus_message_append_basic(message, 'g', v.c_str()) >= 0;
    }
    case 'v': {
        const auto inner = source.chance(4) || depth + 2 >= maxDepth
            ? randomType(source, depth + 4 >= maxDepth ? 4 : 0)
            : std::string(variantTypes[source.byte() % variantTypes.size()]);
        return appendVariant(message, inner, source, context, depth);
    }
    case 'a':
        return appendArray(message, type.substr(1, completeType(type.substr(1))), source, context, depth);
    case '(': {
        if (type == "(iiay)" && !source.chance(4)) {
            return appendPixmap(message, source);
        }
        if (type == "(iiibiiay)" && !source.chance(4)) {
            return appendImage(message, source);
        }
        const auto inner = std::string(type.substr(1, completeType(type) - 2));
        if (sd_bus_message_open_container(message, 'r', inner.c_str()) < 0) {
            return false;
        }
        for (std::string_view rest = inner; !rest.empty();) {
            const auto length = completeType(rest);
            if (length == 0 || !append(message, rest.substr(0, length), source, context, depth + 1)) {
                return false;
            }
            rest.remove_prefix(length);
        }
        return sd_bus_message_close_container(message) >= 0;
    }
    default:
        return false;
    }
}

sd_bus* bus() {
    static sd_bus* const instance = [] {
        int fds[2];
        sd_bus* raw = nullptr;
        // A pipe-backed, started bus builds and seals wire messages without a peer.
        JGT_FUZZ_CHECK(pipe(fds) == 0 && sd_bus_new(&raw) >= 0 && sd_bus_set_fd(raw, fds[0], fds[1]) >= 0 &&
                       dbus::detail::startWithoutFds(raw) >= 0);
        return raw;
    }();
    return instance;
}

using Message = std::unique_ptr<sd_bus_message, decltype(&sd_bus_message_unref)>;

Message build(std::string_view signature, Source& source, const Context& context) {
    sd_bus_message* raw = nullptr;
    if (sd_bus_message_new_signal(bus(), &raw, "/fuzz", "org.jgt.Fuzz", "Fuzz") < 0) {
        return {nullptr, sd_bus_message_unref};
    }
    Message message(raw, sd_bus_message_unref);
    for (std::string_view rest = signature; !rest.empty();) {
        const auto length = completeType(rest);
        if (length == 0 || !append(message.get(), rest.substr(0, length), source, context, 0)) {
            return {nullptr, sd_bus_message_unref};
        }
        rest.remove_prefix(length);
    }
    if (sd_bus_message_seal(message.get(), 1, 0) < 0 || sd_bus_message_rewind(message.get(), true) < 0) {
        return {nullptr, sd_bus_message_unref};
    }
    return message;
}

bool boundedText(std::string_view value, std::size_t limit) {
    return value.size() <= limit && jgt::fuzz::validUtf8(value) && !value.contains('\0');
}

void checkProperties(const dbus::PropertyMap& values, const dbus::PropertySchema& expected) {
    for (const auto& [name, value] : values) {
        const auto type = expected.find(name);
        JGT_FUZZ_CHECK(type != expected.end());
        JGT_FUZZ_CHECK(value.index() == static_cast<std::size_t>(type->second) ||
                       (type->second == dbus::PropertyType::Profiles && value.index() == 5));
        if (const auto* string = std::get_if<std::string>(&value)) {
            JGT_FUZZ_CHECK(jgt::fuzz::validUtf8(*string));
        }
    }
}

void checkMenu(const TrayMenuNode& node, int depth, std::set<std::int32_t>& ids) {
    JGT_FUZZ_CHECK(depth <= tray::maxMenuDepth);
    JGT_FUZZ_CHECK(ids.insert(node.id).second);
    JGT_FUZZ_CHECK(boundedText(node.label, 256));
    JGT_FUZZ_CHECK(!node.toggleState || (*node.toggleState >= -1 && *node.toggleState <= 1));
    for (const auto& child : node.children) {
        checkMenu(child, depth + 1, ids);
    }
}

void checkPixmaps(const std::vector<TrayPixmap>& pixmaps) {
    JGT_FUZZ_CHECK(pixmaps.size() <= tray::maxPixmapsPerArray);
    for (const auto& pixmap : pixmaps) {
        JGT_FUZZ_CHECK(pixmap.width > 0 && pixmap.width <= 256 && pixmap.height > 0 && pixmap.height <= 256);
        JGT_FUZZ_CHECK(pixmap.rgba.size() == static_cast<std::size_t>(pixmap.width) *
                                                 static_cast<std::size_t>(pixmap.height) * 4);
    }
}

void checkMetadata(const TrackMetadata& metadata) {
    for (const auto* value : {&metadata.trackId, &metadata.title, &metadata.album, &metadata.artUrl}) {
        JGT_FUZZ_CHECK(!*value || jgt::fuzz::validUtf8(**value));
    }
    for (const auto& artist : metadata.artists) {
        JGT_FUZZ_CHECK(jgt::fuzz::validUtf8(artist));
    }
    JGT_FUZZ_CHECK(!metadata.length || metadata.length->count() >= 0);
}

void run(unsigned which, sd_bus_message* message, unsigned variant) {
    switch (which) {
    case 0: {
        const auto& expected = schema(variant);
        bool malformed = false;
        if (const auto values = dbus::detail::readProperties(message, expected, &malformed)) {
            checkProperties(*values, expected);
            switch (variant % 10) {
            case 0: (void)network_detail::manager(*values); break;
            case 1: (void)network_detail::device("/org/freedesktop/NetworkManager/Devices/1", *values); break;
            case 2: (void)network_detail::connection("/org/freedesktop/NetworkManager/ActiveConnection/1", *values); break;
            case 3:
                if (const auto ap = network_detail::accessPoint("/org/freedesktop/NetworkManager/AccessPoint/1", *values)) {
                    JGT_FUZZ_CHECK(ap->strength <= 100 && ap->ssid.size() <= 32);
                    JGT_FUZZ_CHECK(jgt::fuzz::validUtf8(ap->displaySsid));
                }
                break;
            case 4: (void)bluetooth_detail::adapter("/org/bluez/hci0", *values); break;
            case 5: (void)bluetooth_detail::device("/org/bluez/hci0/dev_AA_BB", *values); break;
            case 6:
                if (const auto battery = bluetooth_detail::battery(*values)) {
                    JGT_FUZZ_CHECK(*battery <= 100);
                }
                break;
            case 8:
                if (const auto* profiles = dbus::detail::field<std::vector<std::string>>(*values, "Profiles")) {
                    JGT_FUZZ_CHECK(dbus::detail::validProfiles(*profiles));
                }
                break;
            default:
                break;
            }
        }
        break;
    }
    case 1: {
        const auto& expected = schema(variant);
        if (const auto changes = dbus::detail::readChanges(message, "org.jgt.Fuzz", expected); changes && *changes) {
            checkProperties((*changes)->changed, expected);
            for (const auto& name : (*changes)->invalidated) {
                JGT_FUZZ_CHECK(expected.contains(name) && !(*changes)->changed.contains(name));
            }
        }
        break;
    }
    case 2:
        if (const auto managed = bluetooth_detail::readManaged(message); managed && !managed->error) {
            JGT_FUZZ_CHECK(managed->model.adapters.size() <= bluetooth_detail::maxAdapters);
            JGT_FUZZ_CHECK(managed->model.devices.size() <= bluetooth_detail::maxDevices);
        }
        break;
    case 3: {
        const auto domain = (variant & 1) ? media_detail::Domain::Root : media_detail::Domain::Player;
        if (auto patch = media_detail::readProperties(message, domain)) {
            for (const auto& [field, change] : *patch) {
                if (const auto* string = std::get_if<std::string>(&change.value)) {
                    JGT_FUZZ_CHECK(jgt::fuzz::validUtf8(*string));
                } else if (const auto* number = std::get_if<double>(&change.value)) {
                    JGT_FUZZ_CHECK(std::isfinite(*number));
                } else if (const auto* metadata = std::get_if<TrackMetadata>(&change.value)) {
                    checkMetadata(*metadata);
                }
            }
            (void)media_detail::readInvalidated(message, domain, *patch);
        }
        break;
    }
    case 4: {
        unsigned budget = 512;
        if (const auto metadata = media_detail::readMetadata(message, budget); metadata && *metadata) {
            checkMetadata(**metadata);
        }
        break;
    }
    case 5:
        if (const auto request = notifications::readNotify(message)) {
            const auto& value = request->value;
            JGT_FUZZ_CHECK(boundedText(value.appName, 128));
            JGT_FUZZ_CHECK(boundedText(value.appIcon, 512));
            JGT_FUZZ_CHECK(boundedText(value.summary, 512));
            JGT_FUZZ_CHECK(boundedText(value.body, notifications::maxBodyBytes));
            JGT_FUZZ_CHECK(value.actions.size() <= notifications::maxActions);
        }
        break;
    case 6: {
        const auto limit = variant % 2 == 0 ? tray::maxItemPixmapBytes : variant;
        if (const auto item = tray::parseItem(message, 1, limit)) {
            JGT_FUZZ_CHECK(boundedText(item->title, 256));
            JGT_FUZZ_CHECK(boundedText(item->iconThemePath, 1024));
            checkPixmaps(item->pixmaps);
            if (item->tooltip) {
                checkPixmaps(item->tooltip->pixmaps);
            }
            const auto used = tray::pixmapBytes(*item);
            JGT_FUZZ_CHECK(used <= limit && (!item->pixmapsDegraded || used == 0));
        }
        break;
    }
    case 7:
        if (const auto menu = tray::parseMenu(message)) {
            std::set<std::int32_t> ids;
            JGT_FUZZ_CHECK(menu->root.id == 0);
            checkMenu(menu->root, 0, ids);
            JGT_FUZZ_CHECK(ids.size() <= tray::maxMenuNodes);
        }
        break;
    case 8:
        (void)tray::validMenuPropertiesUpdate(message);
        break;
    default:
        if (const auto paths = dbus::detail::readPaths(message, 64)) {
            JGT_FUZZ_CHECK(paths->size() <= 64);
            for (const auto& item : *paths) {
                JGT_FUZZ_CHECK(sd_bus_object_path_is_valid(item.value.c_str()) > 0);
                JGT_FUZZ_CHECK(item.value.size() <= dbus::detail::maxString);
            }
        }
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    Source source(data, size);
    const auto selector = source.byte();
    const auto which = selector % readerCount;
    const auto variant = source.byte();
    const auto hints = context(which, variant);
    const std::string signature = (selector & 0xC0) == 0xC0 ? randomType(source, 0) : signatures[which];
    const auto message = build(signature, source, hints);
    if (message) {
        try {
            run(which, message.get(), variant);
        } catch (const std::bad_alloc&) {
            // The services convert allocation failure into a typed error at the D-Bus boundary.
        }
    }
    return 0;
}
