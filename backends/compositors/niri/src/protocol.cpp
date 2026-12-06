#include "protocol.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

#include <jgt/core/detail/bounded_json.hpp>

namespace jgt::niri::protocol {
namespace {

using Json = nlohmann::json;
using namespace platform;

// Incremental window events can accumulate independently of the line cap.
constexpr std::size_t windowBudget = 16 * 1024 * 1024;
constexpr std::size_t castLimit = 4096;

std::size_t windowBytes(const WindowInfo& item) {
    return sizeof(item) + (item.title ? item.title->size() : 0) +
        (item.appId ? item.appId->size() : 0);
}

auto malformed() {
    return fail(ErrorCode::NIRI_002, "Invalid niri message");
}

const Json& field(const Json& value, std::string_view key) {
    static const Json missing = Json::value_t::discarded;
    const auto it = value.find(key);
    return it == value.end() ? missing : *it;
}

template <class T>
bool read(const Json& value, T& out) {
    if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) {
        if (const auto* n = value.get_ptr<const Json::number_unsigned_t*>()) {
            if (*n > static_cast<std::uint64_t>(std::numeric_limits<T>::max())) {
                return false;
            }
            out = static_cast<T>(*n);
            return true;
        }
        if constexpr (std::is_signed_v<T>) {
            if (const auto* n = value.get_ptr<const Json::number_integer_t*>()) {
                if (*n < std::numeric_limits<T>::min() || *n > std::numeric_limits<T>::max()) {
                    return false;
                }
                out = static_cast<T>(*n);
                return true;
            }
        }
        return false;
    } else if constexpr (std::is_same_v<T, double>) {
        if (!value.is_number()) {
            return false;
        }
        out = value.get<double>();
        return std::isfinite(out);
    } else {
        const auto* item = value.get_ptr<const T*>();
        if (!item) {
            return false;
        }
        out = *item;
        return true;
    }
}

template <class T>
bool read(const Json& value, std::optional<T>& out) {
    if (value.is_null()) {
        out.reset();
        return true;
    }
    T item{};
    if (!read(value, item)) {
        return false;
    }
    out = std::move(item);
    return true;
}

template <class T>
bool read(const Json& value, std::string_view key, T& out) {
    return read(field(value, key), out);
}

Json parse(std::string_view line) {
    auto value = core::detail::BoundedJson::parse(line, 64);
    return value ? std::move(*value) : Json(Json::value_t::discarded);
}

bool workspace(const Json& value, WorkspaceInfo& item) {
    bool urgent{};
    std::optional<std::uint64_t> activeWindow;
    return read(value, "id", item.id.value) && read(value, "idx", item.index) &&
        read(value, "name", item.name) && read(value, "output", item.outputName) &&
        read(value, "is_active", item.active) && read(value, "is_focused", item.focused) &&
        read(value, "is_urgent", urgent) && read(value, "active_window_id", activeWindow);
}

bool timestamp(const Json& value) {
    std::uint64_t seconds{};
    std::uint32_t nanos{};
    return value.is_null() || (read(value, "secs", seconds) && read(value, "nanos", nanos));
}

bool window(const Json& value, WindowInfo& item, std::uint64_t generation) {
    std::optional<std::uint64_t> workspaceId;
    std::optional<std::int32_t> pid;
    bool floating{};
    if (!read(value, "id", item.id.value) || !read(value, "workspace_id", workspaceId) ||
        !read(value, "app_id", item.appId) || !read(value, "title", item.title) ||
        !read(value, "is_focused", item.focused) || !read(value, "is_urgent", item.urgent) ||
        !read(value, "pid", pid) || !read(value, "is_floating", floating) ||
        !field(value, "layout").is_object() || !timestamp(field(value, "focus_timestamp"))) {
        return false;
    }
    if (value.contains("is_fullscreen") && !read(value, "is_fullscreen", item.fullscreen)) return false;
    if (workspaceId) {
        item.workspace = WorkspaceId{*workspaceId, generation};
    }
    return true;
}

bool validOutputName(std::string_view name) {
    if (name.empty() || name.size() > 64) {
        return false;
    }
    for (std::size_t i = 0; i < name.size(); ++i) {
        const auto byte = static_cast<unsigned char>(name[i]);
        if (byte < 0x20 || byte == 0x7f) {
            return false;
        }
        if (byte == 0xc2 && i + 1 < name.size()) {
            const auto next = static_cast<unsigned char>(name[i + 1]);
            if (next >= 0x80 && next <= 0x9f) {
                return false;
            }
        }
    }
    return true;
}

bool cast(const Json& value, CastInfo& item, std::uint64_t generation) {
    const auto* kind = field(value, "kind").get_ptr<const std::string*>();
    const auto& target = field(value, "target");
    if (!kind || !read(value, "stream_id", item.streamId) || !read(value, "session_id", item.sessionId) ||
        !read(value, "is_dynamic_target", item.dynamicTarget) || !read(value, "is_active", item.active) ||
        !target.is_object() || target.size() != 1) {
        return false;
    }
    if (*kind == "PipeWire") {
        item.kind = CastKind::PipeWire;
    } else if (*kind == "WlrScreencopy") {
        item.kind = CastKind::WlrScreencopy;
    }

    const auto entry = target.begin();
    if (entry.key() == "Nothing") {
        return entry->is_object();
    }
    if (entry.key() == "Output") {
        std::string name;
        if (read(*entry, "name", name) && validOutputName(name)) {
            item.target = std::move(name);
            return true;
        }
    } else if (entry.key() == "Window") {
        WindowId id{0, generation};
        if (read(*entry, "id", id.value)) {
            item.target = id;
            return true;
        }
    }
    return false;
}

Result<Json> reply(std::string_view line) {
    auto root = parse(line);
    if (!root.is_object() || root.size() != 1) {
        return malformed();
    }
    auto it = root.begin();
    if (it.key() == "Err" && it->is_string()) {
        return fail(ErrorCode::NIRI_004, "niri rejected the request", {}, ErrorOutcome::NotApplied);
    }
    if (it.key() != "Ok") {
        return malformed();
    }
    return std::move(*it);
}

} // namespace

Result<void> LineBuffer::append(std::string_view bytes, const Consume& consume) {
    while (!bytes.empty()) {
        const auto newline = bytes.find('\n');
        const auto chunk = bytes.substr(0, newline);
        if (chunk.size() > cap_ - partial_.size()) {
            return malformed();
        }
        if (newline == std::string_view::npos) {
            partial_.append(chunk);
            break;
        }
        if (!partial_.empty()) {
            partial_.append(chunk);
        }
        auto result = consume(partial_.empty() ? chunk : std::string_view(partial_));
        partial_.clear();
        if (!result) {
            return result;
        }
        bytes.remove_prefix(newline + 1);
    }
    return {};
}

Result<bool> Model::apply(std::string_view line) {
    const auto root = parse(line);
    if (!root.is_object() || root.size() != 1) {
        return malformed();
    }
    const auto& kind = root.begin().key();
    const auto& value = root.begin().value();

    if (kind == "WorkspacesChanged") {
        const auto& items = field(value, "workspaces");
        if (!items.is_array()) {
            return malformed();
        }
        decltype(workspaces_) replacement;
        for (const auto& entry : items) {
            WorkspaceInfo item{.id = {0, generation_}, .name = {}, .outputName = {}};
            if (!workspace(entry, item) || !replacement.emplace(item.id.value, std::move(item)).second) {
                return malformed();
            }
        }
        workspaces_ = std::move(replacement);
        baseline_ |= workspacesBit;
    } else if (kind == "WindowsChanged") {
        const auto& items = field(value, "windows");
        if (!items.is_array()) {
            return malformed();
        }
        decltype(windows_) replacement;
        std::size_t bytes = 0;
        for (const auto& entry : items) {
            WindowInfo item{.id = {0, generation_}, .workspace = {}, .appId = {}, .title = {}};
            if (!window(entry, item, generation_) || windowBytes(item) > windowBudget - bytes) {
                return malformed();
            }
            bytes += windowBytes(item);
            if (!replacement.emplace(item.id.value, std::move(item)).second) {
                return malformed();
            }
        }
        windows_ = std::move(replacement);
        windowBytes_ = bytes;
        baseline_ |= windowsBit;
    } else if (kind == "KeyboardLayoutsChanged") {
        const auto& layouts = field(value, "keyboard_layouts");
        const auto& names = field(layouts, "names");
        std::size_t index{};
        if (!names.is_array() || !read(layouts, "current_idx", index) || index >= names.size()) {
            return malformed();
        }
        std::vector<std::string> replacement;
        for (const auto& name : names) {
            std::string text;
            if (!read(name, text)) {
                return malformed();
            }
            replacement.push_back(std::move(text));
        }
        layouts_ = std::move(replacement);
        layout_ = index;
        baseline_ |= layoutsBit;
    } else if (kind == "WorkspaceActivated") {
        std::uint64_t id{};
        bool focused{};
        if (!read(value, "id", id) || !read(value, "focused", focused) || !workspaces_.contains(id)) {
            return malformed();
        }
        const auto& output = workspaces_.at(id).outputName;
        for (auto& [key, item] : workspaces_) {
            if (item.outputName == output) {
                item.active = key == id;
            }
            if (focused) {
                item.focused = key == id;
            }
        }
    } else if (kind == "WorkspaceUrgencyChanged" || kind == "WorkspaceActiveWindowChanged") {
        std::uint64_t id{};
        bool urgent{};
        std::optional<std::uint64_t> active;
        const bool valid = kind == "WorkspaceUrgencyChanged"
            ? read(value, "id", id) && read(value, "urgent", urgent)
            : read(value, "workspace_id", id) && read(value, "active_window_id", active);
        // The referenced window may be announced later in the stream.
        if (!valid || !workspaces_.contains(id)) {
            return malformed();
        }
        return false;
    } else if (kind == "WindowOpenedOrChanged") {
        WindowInfo item{.id = {0, generation_}, .workspace = {}, .appId = {}, .title = {}};
        if (!window(field(value, "window"), item, generation_)) {
            return malformed();
        }
        const auto existing = windows_.find(item.id.value);
        const auto replacedBytes = existing == windows_.end() ? 0 : windowBytes(existing->second);
        const auto retained = windowBytes_ - replacedBytes;
        if (windowBytes(item) > windowBudget - retained) {
            return malformed();
        }
        windowBytes_ = retained + windowBytes(item);
        if (item.focused) {
            for (auto& [id, other] : windows_) {
                other.focused = false;
            }
        }
        windows_.insert_or_assign(item.id.value, std::move(item));
    } else if (kind == "WindowClosed") {
        std::uint64_t id{};
        if (!read(value, "id", id)) {
            return malformed();
        }
        const auto closed = windows_.find(id);
        if (closed == windows_.end()) {
            return malformed();
        }
        windowBytes_ -= windowBytes(closed->second);
        windows_.erase(closed);
    } else if (kind == "WindowFocusChanged") {
        std::optional<std::uint64_t> id;
        if (!read(value, "id", id) || (id && !windows_.contains(*id))) {
            return malformed();
        }
        for (auto& [key, item] : windows_) {
            item.focused = key == id;
        }
    } else if (kind == "WindowUrgencyChanged") {
        std::uint64_t id{};
        bool urgent{};
        if (!read(value, "id", id) || !read(value, "urgent", urgent) || !windows_.contains(id)) {
            return malformed();
        }
        windows_.at(id).urgent = urgent;
    } else if (kind == "WindowLayoutsChanged") {
        const auto& changes = field(value, "changes");
        if (!changes.is_array()) {
            return malformed();
        }
        for (const auto& change : changes) {
            std::uint64_t id{};
            if (!change.is_array() || change.size() != 2 || !read(change[0], id) ||
                !change[1].is_object() || !windows_.contains(id)) {
                return malformed();
            }
        }
        return false;
    } else if (kind == "WindowFocusTimestampChanged") {
        std::uint64_t id{};
        if (!read(value, "id", id) || !timestamp(field(value, "focus_timestamp")) || !windows_.contains(id)) {
            return malformed();
        }
        return false;
    } else if (kind == "KeyboardLayoutSwitched") {
        std::size_t index{};
        if (!read(value, "idx", index) || index >= layouts_.size()) {
            return malformed();
        }
        layout_ = index;
    } else if (kind == "OverviewOpenedOrClosed") {
        bool open{};
        if (!read(value, "is_open", open)) {
            return malformed();
        }
        overviewOpen_ = open;
    } else if (kind == "CastsChanged" || kind == "CastStartedOrChanged" || kind == "CastStopped") {
        const auto invalidateCasts = [&] {
            casts_.clear();
            castsStale_ = true;
            return malformed();
        };
        if (kind == "CastsChanged") {
            const auto& items = field(value, "casts");
            if (!items.is_array() || items.size() > castLimit) {
                return invalidateCasts();
            }
            decltype(casts_) replacement;
            for (const auto& entry : items) {
                CastInfo item;
                if (!cast(entry, item, generation_) || !replacement.emplace(item.streamId, std::move(item)).second) {
                    return invalidateCasts();
                }
            }
            casts_ = std::move(replacement);
        } else if (kind == "CastStartedOrChanged") {
            CastInfo item;
            if (!cast(field(value, "cast"), item, generation_) ||
                (casts_.size() == castLimit && !casts_.contains(item.streamId))) {
                return invalidateCasts();
            }
            casts_.insert_or_assign(item.streamId, std::move(item));
        } else {
            std::uint64_t id{};
            if (!read(value, "stream_id", id)) {
                return invalidateCasts();
            }
            casts_.erase(id);
        }
        castsStale_ = false;
    } else {
        bool flag{};
        if (kind == "ConfigLoaded" && !read(value, "failed", flag)) {
            return malformed();
        }
        return false;
    }
    return true;
}

CompositorSnapshot Model::snapshot() const {
    CompositorSnapshot result;
    result.generation = generation_;
    result.outputs = outputs_;
    result.workspacesStale = (baseline_ & workspacesBit) == 0;
    result.windowsStale = (baseline_ & windowsBit) == 0;
    result.keyboardLayoutsStale = (baseline_ & layoutsBit) == 0;
    result.keyboardLayouts = layouts_;
    result.activeKeyboardLayout = layout_;
    result.overviewOpen = overviewOpen_.value_or(false);
    result.overviewStale = !overviewOpen_;
    result.castsStale = castsStale_;
    for (const auto& [id, item] : casts_) {
        result.casts.push_back(item);
    }
    for (const auto& [id, item] : workspaces_) {
        result.workspaces.push_back(item);
    }
    std::ranges::sort(result.workspaces, [](const auto& a, const auto& b) {
        return std::tie(a.outputName, a.index, a.id.value) < std::tie(b.outputName, b.index, b.id.value);
    });
    const auto focused = std::ranges::find(result.workspaces, true, &WorkspaceInfo::focused);
    if (focused != result.workspaces.end()) {
        result.focusedOutput = focused->outputName;
    }
    for (const auto& [id, item] : windows_) {
        result.windows.push_back(item);
    }
    return result;
}

CompositorCapabilities Model::capabilities() const {
    CompositorCapabilities result;
    using Kind = CompositorActionKind;
    if (baseline_ & workspacesBit) {
        result.actions.insert(result.actions.end(), {Kind::FocusWorkspace, Kind::FocusWorkspaceRelative,
                                                     Kind::FocusOutput});
    }
    if (baseline_ & windowsBit) {
        result.actions.insert(result.actions.end(), {Kind::FocusWindow, Kind::CloseWindow});
    }
    if ((baseline_ & (workspacesBit | windowsBit)) == (workspacesBit | windowsBit)) {
        result.actions.push_back(Kind::MoveWindowToWorkspace);
    }
    result.overview = overviewOpen_.has_value();
    result.casts = !castsStale_;
    result.keyboardLayoutSwitching = (baseline_ & layoutsBit) != 0;
    if (result.overview) {
        result.actions.push_back(Kind::ToggleOverview);
    }
    if (result.keyboardLayoutSwitching) {
        result.actions.push_back(Kind::SwitchKeyboardLayout);
    }
    return result;
}

bool currentGeneration(const CompositorAction& action, std::uint64_t generation) {
    return std::visit([generation](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, FocusWorkspace>) {
            return item.workspace.generation == generation;
        } else if constexpr (std::is_same_v<T, MoveWindowToWorkspace>) {
            return item.window.generation == generation && item.workspace.generation == generation;
        } else if constexpr (std::is_same_v<T, FocusWindow> || std::is_same_v<T, CloseWindow>) {
            return item.window.generation == generation;
        } else {
            return true;
        }
    }, action);
}

Result<std::string> encodeAction(const CompositorAction& action) {
    const auto invalidOutput = [] {
        return fail(ErrorCode::NIRI_007, "Invalid niri output name", {}, ErrorOutcome::NotApplied);
    };
    if (const auto* focus = std::get_if<FocusOutput>(&action); focus && !validOutputName(focus->name)) {
        return invalidOutput();
    }
    const auto body = std::visit([](const auto& item) -> nlohmann::ordered_json {
        using Wire = nlohmann::ordered_json;
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, FocusWorkspace>) {
            return {{"FocusWorkspace", {{"reference", {{"Id", item.workspace.value}}}}}};
        } else if constexpr (std::is_same_v<T, MoveWindowToWorkspace>) {
            return {{"MoveWindowToWorkspace", {{"window_id", item.window.value},
                {"reference", {{"Id", item.workspace.value}}}, {"focus", false}}}};
        } else if constexpr (std::is_same_v<T, FocusWindow>) {
            return {{"FocusWindow", {{"id", item.window.value}}}};
        } else if constexpr (std::is_same_v<T, CloseWindow>) {
            return {{"CloseWindow", {{"id", item.window.value}}}};
        } else if constexpr (std::is_same_v<T, ToggleOverview>) {
            return {{"ToggleOverview", Wire::object()}};
        } else if constexpr (std::is_same_v<T, SwitchKeyboardLayout>) {
            if (const auto* index = std::get_if<SwitchKeyboardLayout::Index>(&item.target)) {
                return {{"SwitchLayout", {{"layout", {{"Index", index->value}}}}}};
            }
            return {{"SwitchLayout", {{"layout",
                std::holds_alternative<SwitchKeyboardLayout::Next>(item.target) ? "Next" : "Prev"}}}};
        } else if constexpr (std::is_same_v<T, FocusWorkspaceRelative>) {
            return {{item.direction == FocusWorkspaceRelative::Direction::Up ? "FocusWorkspaceUp" :
                "FocusWorkspaceDown", Wire::object()}};
        } else if constexpr (std::is_same_v<T, FocusOutput>) {
            return {{"FocusMonitor", {{"output", item.name}}}};
        }
    }, action);
    try {
        return nlohmann::ordered_json{{"Action", body}}.dump() + '\n';
    } catch (const Json::type_error&) {
        return invalidOutput();
    }
}

Result<void> parseHandled(std::string_view line) {
    auto value = reply(line);
    if (!value) {
        return std::unexpected(value.error());
    }
    if (*value != "Handled") {
        return malformed();
    }
    return {};
}

Result<std::string> parseVersion(std::string_view line) {
    auto value = reply(line);
    if (!value) {
        return std::unexpected(value.error());
    }
    std::string version;
    if (!value->is_object() || value->size() != 1 || !read(*value, "Version", version) || version.empty()) {
        return malformed();
    }
    return version;
}

Result<std::vector<OutputInfo>> parseOutputs(std::string_view line) {
    auto value = reply(line);
    if (!value) {
        return std::unexpected(value.error());
    }
    const auto& outputs = field(*value, "Outputs");
    if (!value->is_object() || value->size() != 1 || !outputs.is_object()) {
        return malformed();
    }
    std::vector<OutputInfo> result;
    for (const auto& [name, entry] : outputs.items()) {
        OutputInfo item{};
        const auto& logical = field(entry, "logical");
        const auto& modes = field(entry, "modes");
        const auto& serial = field(entry, "serial");
        std::optional<std::size_t> mode;
        if (!read(entry, "name", item.name) || item.name != name || !read(entry, "make", item.make) ||
            !read(entry, "model", item.model) || !modes.is_array() || !read(entry, "current_mode", mode)) {
            return malformed();
        }
        if (!serial.is_discarded() && !serial.is_null()) {
            const auto* text = serial.get_ptr<const std::string*>();
            if (!text || text->size() > 256 || text->find('\0') != text->npos) {
                return malformed();
            }
            item.serial = *text;
        }
        for (std::size_t i = 0; i < modes.size(); ++i) {
            const auto& current = modes[i];
            std::int32_t width{}, height{};
            std::uint32_t refresh{};
            bool preferred{};
            if (!read(current, "width", width) || !read(current, "height", height) ||
                !read(current, "refresh_rate", refresh) || !read(current, "is_preferred", preferred)) {
                return malformed();
            }
            if (mode == i) {
                item.pixelWidth = width;
                item.pixelHeight = height;
                item.refreshMilliHz = refresh;
            }
        }
        if ((mode && *mode >= modes.size()) || (!logical.is_null() &&
            (!read(logical, "x", item.logicalX) || !read(logical, "y", item.logicalY) ||
             !read(logical, "width", item.logicalWidth) || !read(logical, "height", item.logicalHeight) ||
             !read(logical, "scale", item.scale) || item.scale <= 0.0))) {
            return malformed();
        }
        result.push_back(std::move(item));
    }
    return result;
}

} // namespace jgt::niri::protocol
