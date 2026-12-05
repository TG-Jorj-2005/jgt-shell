#pragma once

#include <cstddef>
#include <optional>

#include <jgt/core/result.hpp>
#include <jgt/core/time.hpp>
#include <jgt/engine/draw_list.hpp>

namespace jgt::engine {

struct TargetId {
    std::uint64_t value = 0;
    bool operator==(const TargetId&) const = default;
};

struct FrameInput {
    PhysicalSize size;
    Scale scale;
    std::span<const LogicalRect> damage;
    Color clearColor;
    std::uint64_t targetGeneration = 0;
    core::MonoTime frameTime{};
};

// A backend-generated token, valid only for the current frame.
struct FramePlan {
    TargetId target;
    std::uint64_t serial = 0;
};

struct PresentReceipt {
    TargetId target;
    std::uint64_t frameSerial = 0;
    std::uint64_t targetGeneration = 0;
};

struct RenderStats {
    std::uint64_t drawCalls = 0;
    std::uint64_t batches = 0;
    std::size_t textureBytes = 0;
    std::uint64_t fullFrames = 0;
    std::uint64_t partialFrames = 0;
    double lastRepairedAreaFraction = 0;
};

class RenderBackend {
public:
    virtual ~RenderBackend() = default;

    // Texture rows are top-down. New storage must be uploaded before sampling.
    virtual Result<TextureId> createTexture(TextureFormat, PhysicalSize) = 0;
    virtual Result<void> updateTexture(TextureId, PhysicalRect, std::span<const std::byte>,
                                       std::size_t stride) = 0;
    virtual Result<void> destroyTexture(TextureId) = 0;

    // One active frame. Each draw span must balance its own stacks.
    virtual Result<FramePlan> beginFrame(TargetId, const FrameInput&) = 0;
    virtual Result<void> draw(const FramePlan&, std::span<const DrawCommand>) = 0;
    // Supply damage before drawing. A late override must fit within any repair
    // region chosen at beginFrame.
    virtual Result<PresentReceipt> present(
        FramePlan&&, std::optional<std::span<const LogicalRect>> damage = {}) = 0;
    virtual void abandon(FramePlan&&) noexcept = 0;
    // Successful rebuilding invalidates all existing texture IDs.
    virtual Result<void> rebuild() = 0;
    virtual RenderStats stats() const noexcept = 0;
};

} // namespace jgt::engine
