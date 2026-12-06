#pragma once

#include <jgt/engine/render_backend.hpp>
#include <jgt/engine/svg_rasterizer.hpp>

namespace jgt::engine {

struct ImageRequest {
    std::filesystem::path source;
    LogicalSize target;
    Scale scale{};
    os::JobPriority priority = os::JobPriority::Interactive;
};

// Loop-thread only. The backend and worker pool outlive the cache.
class TextureCache {
public:
    static std::size_t profileBudget(os::WorkerProfile) noexcept;

    TextureCache(RenderBackend&, os::WorkerPool&, os::MemoryLedger, std::size_t byteBudget,
                 std::function<void()> wake = {}, std::unique_ptr<SvgRasterizer> = {});
    ~TextureCache();
    TextureCache(const TextureCache&) = delete;
    TextureCache& operator=(const TextureCache&) = delete;

    Result<os::RequestHandle> request(const ImageRequest&, os::Completion<TextureId>);
    // Call once per frame tick, outside frame submission. Returns bytes attempted.
    std::size_t uploadFrame(std::size_t byteCap);
    bool hasPendingUploads() const noexcept;

    // Pin draw-list textures until the enclosing renderer frame is submitted or abandoned.
    bool pinForFrame(TextureId) noexcept;
    void endFrame() noexcept;
    void setBudget(std::size_t);
    std::size_t bytes() const noexcept;
    std::size_t entries() const noexcept;

    // Forget device IDs after device loss. Cancel all jobs and outstanding callbacks.
    void invalidate() noexcept;
    std::uint64_t generation() const noexcept;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

} // namespace jgt::engine
