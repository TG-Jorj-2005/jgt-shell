#include <jgt/launcher/windows.hpp>

#include <algorithm>
#include <charconv>
#include <new>

#include "provider_support.hpp"
#include "text_support.hpp"

namespace jgt::launcher {
namespace {

using namespace extensions;
constexpr std::size_t maxSearchBytes = 4096;

std::string windowResultId(platform::WindowId id) {
    return std::to_string(id.generation) + ":" + std::to_string(id.value);
}

std::optional<platform::WindowId> parseWindowId(std::string_view text) {
    if (text.size() > 41) {
        return std::nullopt;
    }
    const auto separator = text.find(':');
    if (separator == std::string_view::npos) {
        return std::nullopt;
    }
    platform::WindowId id;
    const auto begin = text.data();
    const auto middle = begin + separator;
    const auto end = begin + text.size();
    const auto generation = std::from_chars(begin, middle, id.generation);
    const auto value = std::from_chars(middle + 1, end, id.value);
    if (generation.ec != std::errc{} || generation.ptr != middle || value.ec != std::errc{} ||
        value.ptr != end || windowResultId(id) != text) {
        return std::nullopt;
    }
    return id;
}

bool matches(std::string_view value, std::string_view needle) {
    if (value.size() > maxSearchBytes) {
        return false;
    }
    const auto match = std::ranges::search(value, needle,
        [](char a, char b) { return detail::asciiLower(a) == detail::asciiLower(b); });
    return needle.empty() || !match.empty();
}

} // namespace

WindowsProvider::WindowsProvider(const core::Observable<platform::CompositorSnapshot>& snapshots,
                                 Focus focus, core::MonotonicNow now)
    : snapshots_(snapshots), focus_(std::move(focus)), now_(now ? std::move(now) : core::monoNow) {}

Result<RequestHandle> WindowsProvider::query(LauncherQuery query, std::stop_token cancellation,
                                             Completion<LauncherResults> completion) try {
    if (!completion) {
        return fail(ErrorCode::EXT_001, "Windows completion is required");
    }
    if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active) {
        return std::unexpected(active.error());
    }
    const auto snapshot = snapshots_.snapshot().value;
    LauncherResults results{query.id, {}};
    if (!snapshot || snapshot->windowsStale) {
        results.availability = core::Availability::Unavailable;
        return detail::deliver<LauncherResults>(completion, std::move(results));
    }
    if (query.text.size() > maxSearchBytes || !detail::validUtf8(query.text)) {
        return detail::deliver<LauncherResults>(completion, std::move(results));
    }
    auto remaining = query.maxResultBytes;
    for (const auto& window : snapshot->windows) {
        if (results.entries.size() == query.maxResults || remaining == 0) {
            break;
        }
        if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active) {
            return detail::deliver<LauncherResults>(completion, std::unexpected(active.error()));
        }
        const auto title = window.title ? std::string_view(*window.title) : std::string_view{};
        const auto app = window.appId ? std::string_view(*window.appId) : std::string_view{};
        if (window.id.generation != snapshot->generation || title.size() > maxSearchBytes ||
            app.size() > maxSearchBytes || !detail::validUtf8(title) || !detail::validUtf8(app) ||
            (!matches(title, query.text) && !matches(app, query.text))) {
            continue;
        }
        auto id = windowResultId(window.id);
        const auto label = !title.empty() ? title : (!app.empty() ? app : "Window");
        const auto subtitle = label == app ? std::string_view{} : app;
        const auto bytes = id.size() + label.size() + subtitle.size();
        if (bytes <= remaining) {
            remaining -= bytes;
            results.entries.push_back({std::move(id), std::string(label), std::string(subtitle), {}});
        }
    }
    if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active) {
        return detail::deliver<LauncherResults>(completion, std::unexpected(active.error()));
    }
    return detail::deliver<LauncherResults>(completion, std::move(results));
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::CORE_003, "Windows query allocation failed");
}

Result<RequestHandle> WindowsProvider::activate(LauncherResultId result, ActionContext context,
                                                Completion<ActionReceipt> completion) try {
    if (!completion || !focus_) {
        return fail(ErrorCode::EXT_001, "Windows focus port or completion is unavailable");
    }
    if (auto active = detail::checkDeadline(now_, context.deadline); !active) {
        return std::unexpected(active.error());
    }
    const auto id = parseWindowId(result);
    const auto snapshot = snapshots_.snapshot().value;
    if (!id || !snapshot || snapshot->windowsStale || id->generation != snapshot->generation ||
        !std::ranges::contains(snapshot->windows, *id, &platform::WindowInfo::id)) {
        return detail::deliver<ActionReceipt>(completion, fail(ErrorCode::LAUNCHER_009, "Window is no longer available"));
    }
    if (auto active = detail::checkDeadline(now_, context.deadline); !active) {
        return detail::deliver<ActionReceipt>(completion, std::unexpected(active.error()));
    }
    if (auto focused = focus_(*id); !focused) {
        return detail::deliver<ActionReceipt>(completion, std::unexpected(focused.error()));
    }
    return detail::deliver<ActionReceipt>(completion, ActionReceipt::Accepted);
} catch (...) {
    return fail(ErrorCode::EXT_001, "Windows activation failed");
}

} // namespace jgt::launcher
