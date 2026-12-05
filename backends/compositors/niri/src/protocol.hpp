#pragma once

#include <map>
#include <functional>
#include <string_view>

#include <jgt/core/result.hpp>
#include <jgt/platform/compositor_adapter.hpp>

namespace jgt::niri::protocol {

class LineBuffer {
public:
    using Consume = std::move_only_function<Result<void>(std::string_view) const>;
    explicit LineBuffer(std::size_t cap) : cap_(cap) {}
    Result<void> append(std::string_view bytes, const Consume& consume);

private:
    std::size_t cap_;
    std::string partial_;
};

class Model {
public:
    explicit Model(std::uint64_t generation) : generation_(generation) {}
    Result<bool> apply(std::string_view line);
    bool complete() const noexcept { return baseline_ == (workspacesBit | windowsBit | layoutsBit); }
    bool castsStale() const noexcept { return castsStale_; }
    platform::CompositorSnapshot snapshot() const;
    platform::CompositorCapabilities capabilities() const;
    void setOutputs(std::vector<platform::OutputInfo> outputs) { outputs_ = std::move(outputs); }

private:
    static constexpr unsigned workspacesBit = 1, windowsBit = 2, layoutsBit = 4;
    std::uint64_t generation_;
    unsigned baseline_ = 0;
    std::map<std::uint64_t, platform::WorkspaceInfo> workspaces_;
    std::map<std::uint64_t, platform::WindowInfo> windows_;
    std::size_t windowBytes_ = 0;
    std::vector<std::string> layouts_;
    std::optional<std::size_t> layout_;
    std::vector<platform::OutputInfo> outputs_;
    std::optional<bool> overviewOpen_;
    std::map<std::uint64_t, platform::CastInfo> casts_;
    bool castsStale_ = true;
};

bool currentGeneration(const platform::CompositorAction& action, std::uint64_t generation);
Result<std::string> encodeAction(const platform::CompositorAction& action);
Result<void> parseHandled(std::string_view line);
Result<std::string> parseVersion(std::string_view line);
Result<std::vector<platform::OutputInfo>> parseOutputs(std::string_view line);

} // namespace jgt::niri::protocol
