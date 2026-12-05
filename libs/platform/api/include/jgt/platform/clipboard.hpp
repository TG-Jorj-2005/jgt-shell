#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <jgt/core/event_loop.hpp>
#include <jgt/core/observable.hpp>

namespace jgt::platform {

inline constexpr std::size_t maxClipboardMimeTypes = 64;
inline constexpr std::size_t maxClipboardMimeBytes = 256;

struct ClipboardSelection {
    std::uint64_t generation = 0;
    bool available = false;
    // An incomplete MIME list cannot rule out a secret hint.
    bool complete = true;
    std::vector<std::string> mimeTypes;
};

struct ClipboardData {
    std::string mime;
    std::string bytes;
};

class ClipboardPort {
public:
    using Completion = std::move_only_function<void(Result<std::string>)>;

    virtual ~ClipboardPort() = default;
    virtual const core::Observable<ClipboardSelection>& selection() const noexcept = 0;
    // Read only from this offer generation. Destroying the subscription cancels delivery.
    virtual Result<core::Subscription> read(std::uint64_t generation, std::string mime,
                                            std::size_t maxBytes, core::MonoTime deadline,
                                            Completion completion) = 0;
    virtual Result<void> setSelection(std::vector<ClipboardData> contents) = 0;
};

} // namespace jgt::platform
