#pragma once

#include <array>
#include <complex>

#include <jgt/audio/backend.hpp>

namespace jgt::audio {

class Fft {
public:
    static Result<Fft> create(std::size_t size);
    // Forward, unnormalized FFT in place. The span must have the configured size.
    Result<void> transform(std::span<std::complex<float>> data) const noexcept;

private:
    explicit Fft(std::size_t size);
    std::vector<std::complex<float>> roots_;
};

inline constexpr unsigned maxVisualizerBands = 128;
inline constexpr float visualizerFloorDb = -90.0F;

struct VisualizerConfig {
    unsigned fftSize = 2048;
    unsigned bands = 32;
    float minHz = 30.0F;
    float maxHz = 16000.0F;
    float attackSeconds = 0.045F;
    float decaySeconds = 0.22F;
    unsigned fps = 60;
};

struct VisualizerFrame {
    std::array<float, maxVisualizerBands> db{};
    unsigned bands = 0; // Zero means no current samples.
};

class Visualizer {
public:
    static Result<Visualizer> create(VisualizerConfig config, CaptureFormat format = {});
    // A block is evaluated only if publication is due. No allocations occur in push().
    std::optional<VisualizerFrame> push(std::span<const float> interleaved, core::MonoTime now) noexcept;
    void setFpsCap(std::optional<unsigned> cap) noexcept;
    void reset() noexcept;

private:
    struct BinRange { unsigned first; unsigned end; };
    Visualizer(VisualizerConfig config, CaptureFormat format, Fft fft);
    VisualizerFrame analyze(core::MonoTime now) noexcept;

    VisualizerConfig config_;
    CaptureFormat format_;
    Fft fft_;
    std::vector<float> hann_;
    std::vector<std::complex<float>> samples_;
    std::array<BinRange, maxVisualizerBands> bins_{};
    VisualizerFrame smoothed_;
    float normalization_ = 1.0F;
    unsigned filled_ = 0;
    unsigned fps_;
    std::optional<core::MonoTime> last_;
};

} // namespace jgt::audio
