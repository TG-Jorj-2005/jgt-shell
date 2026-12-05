#pragma once

#include <utility>

#include <jgt/extensions/launcher_provider.hpp>

namespace jgt::launcher::detail {

inline Result<void> checkDeadline(const core::MonotonicNow& now, core::MonoTime deadline,
                                  std::stop_token cancellation = {}) noexcept {
    if (cancellation.stop_requested())
        return fail(ErrorCode::LAUNCHER_002, "Launcher query cancelled");
    if (now() >= deadline)
        return fail(ErrorCode::LAUNCHER_002, "Launcher deadline elapsed");
    if (cancellation.stop_requested())
        return fail(ErrorCode::LAUNCHER_002, "Launcher query cancelled");
    return {};
}

inline std::size_t resultBytes(const extensions::LauncherResult& entry) noexcept {
    return entry.id.size() + entry.title.size() + entry.subtitle.size() + entry.icon.size();
}

template <typename T>
Result<extensions::RequestHandle> deliver(extensions::Completion<T>& completion,
                                         Result<T> result) {
    try {
        completion(std::move(result));
        return extensions::RequestHandle{};
    } catch (...) {
        return fail(ErrorCode::EXT_001, "Launcher completion failed");
    }
}

} // namespace jgt::launcher::detail
