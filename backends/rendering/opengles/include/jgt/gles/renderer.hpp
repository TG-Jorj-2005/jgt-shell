#pragma once

#include <filesystem>
#include <functional>
#include <memory>

#include <jgt/engine/render_backend.hpp>

namespace jgt::wayland { class Surface; }

namespace jgt::gles {

struct RendererOptions {
    std::size_t textureBudgetBytes = 32 * 1024 * 1024;
    // Called synchronously on startup shader failure with a bounded driver log.
    // The string view is borrowed for the call.
    std::move_only_function<void(const Error&, std::string_view)> shaderDiagnostic;
    // Optional vendor manifest used only during the initial display initialization.
    std::filesystem::path vendorLibraryFile{};
    bool partialRedraw = false;
};

enum class VendorPinResult { NotRequested, Applied, UserOverride, EnvironmentUpdateFailed };

struct RendererInfo {
    std::string_view renderer;
    bool software = false;
    std::string_view eglVendor;
    std::string_view eglVersion;
    std::string_view glVendor;
    std::string_view glVersion;
};

struct TargetRenderStats {
    // Damage posted with the last swap, in buffer pixels with a top-left origin. With
    // render.partialRedraw off it is the full buffer.
    std::optional<engine::PhysicalRect> lastSwapDamage;
    // Share of the buffer redrawn by the last presented frame (1.0 for a full repaint).
    double lastRepairedAreaFraction = 1.0;
};

// Loop-thread only. Each attached Wayland surface must outlive its attachment.
// The caller applies graphics policy using info() before presenting.
class Renderer final : public engine::RenderBackend {
public:
    // Initializes EGL and attaches the first configured target.
    static Result<std::unique_ptr<Renderer>> create(
        wayland::Surface&, RendererOptions = {}, VendorPinResult* = nullptr);
    ~Renderer() override;

    // Idempotent for a surface already attached to this renderer.
    Result<engine::TargetId> attach(wayland::Surface&);
    void detach(engine::TargetId) noexcept;
    RendererInfo info() const noexcept;

    Result<engine::TextureId> createTexture(engine::TextureFormat, engine::PhysicalSize) override;
    Result<void> updateTexture(engine::TextureId, engine::PhysicalRect,
                               std::span<const std::byte>, std::size_t stride) override;
    Result<void> destroyTexture(engine::TextureId) override;

    Result<engine::FramePlan> beginFrame(engine::TargetId, const engine::FrameInput&) override;
    Result<void> draw(const engine::FramePlan&, std::span<const engine::DrawCommand>) override;
    Result<engine::PresentReceipt> present(
        engine::FramePlan&&, std::optional<std::span<const engine::LogicalRect>> damage = {}) override;
    void abandon(engine::FramePlan&&) noexcept override;
    Result<void> rebuild() override;
    engine::RenderStats stats() const noexcept override;
    TargetRenderStats targetStats(engine::TargetId) const noexcept;

private:
    struct Impl;
    explicit Renderer(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> impl_;
};

} // namespace jgt::gles
