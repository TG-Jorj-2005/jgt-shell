#include <jgt/audio/visualizer.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace jgt::audio {
namespace {

constexpr auto tau = 2.0F * std::numbers::pi_v<float>;

} // namespace

Fft::Fft(std::size_t size) : roots_(size / 2) {
    for (std::size_t k = 0; k < roots_.size(); ++k) {
        roots_[k] = std::polar(1.0F, -tau * static_cast<float>(k) / static_cast<float>(size));
    }
}

Result<Fft> Fft::create(std::size_t size) {
    if (size < 256 || size > 4096 || !std::has_single_bit(size)) {
        return fail(ErrorCode::CORE_003, "Invalid FFT size");
    }
    try {
        return Fft(size);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not allocate FFT");
    }
}

Result<void> Fft::transform(std::span<std::complex<float>> data) const noexcept {
    const auto size = data.size();
    if (size != 2 * roots_.size() || size == 0) {
        return fail(ErrorCode::CORE_003, "FFT buffer size does not match");
    }
    for (std::size_t i = 1, reversed = 0; i < size; ++i) {
        auto bit = size / 2;
        for (; (reversed & bit) != 0; bit /= 2) {
            reversed ^= bit;
        }
        reversed ^= bit;
        if (i < reversed) {
            std::swap(data[i], data[reversed]);
        }
    }

    for (std::size_t width = 2; width <= size; width *= 2) {
        const auto half = width / 2;
        const auto stride = size / width;
        for (std::size_t start = 0; start < size; start += width) {
            for (std::size_t k = 0; k < half; ++k) {
                const auto even = data[start + k];
                const auto odd = data[start + k + half] * roots_[k * stride];
                data[start + k] = even + odd;
                data[start + k + half] = even - odd;
            }
        }
    }
    return {};
}

Result<Visualizer> Visualizer::create(VisualizerConfig config, CaptureFormat format) {
    if (format.rate < 8000 || format.rate > 192000 || format.channels == 0 || format.channels > 8 ||
        config.bands == 0 || config.bands > maxVisualizerBands || config.fps == 0 || config.fps > 240 ||
        !std::isfinite(config.minHz) || !std::isfinite(config.maxHz) ||
        config.minHz < 1.0F || config.maxHz <= config.minHz ||
        config.maxHz > static_cast<float>(format.rate) / 2.0F ||
        !std::isfinite(config.attackSeconds) || !std::isfinite(config.decaySeconds) ||
        config.attackSeconds <= 0.0F || config.decaySeconds <= 0.0F) {
        return fail(ErrorCode::CORE_003, "Invalid visualizer configuration");
    }
    auto fft = Fft::create(config.fftSize);
    if (!fft) {
        return std::unexpected(fft.error());
    }
    try {
        return Visualizer(config, format, std::move(*fft));
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not allocate visualizer");
    }
}

Visualizer::Visualizer(VisualizerConfig config, CaptureFormat format, Fft fft)
    : config_(config), format_(format), fft_(std::move(fft)), hann_(config.fftSize),
      samples_(config.fftSize), fps_(config.fps) {
    float sum = 0;
    for (unsigned i = 0; i < config.fftSize; ++i) {
        hann_[i] = 0.5F * (1.0F - std::cos(tau * static_cast<float>(i) /
                                           static_cast<float>(config.fftSize - 1)));
        sum += hann_[i];
    }
    normalization_ = 2.0F / sum;

    const auto binHz = static_cast<float>(format.rate) / static_cast<float>(config.fftSize);
    const auto lastBin = config.fftSize / 2;
    const auto ratio = config.maxHz / config.minHz;
    float low = config.minHz;
    for (unsigned band = 0; band < config.bands; ++band) {
        const auto high = config.minHz * std::pow(ratio, static_cast<float>(band + 1) /
                                                         static_cast<float>(config.bands));
        auto first = std::clamp(static_cast<unsigned>(std::ceil(low / binHz)), 1U, lastBin);
        const auto end = std::clamp(static_cast<unsigned>(std::ceil(high / binHz)), 1U, lastBin + 1);
        // Narrow bands below the FFT's resolution use the nearest non-DC bin.
        if (end <= first) {
            first = std::clamp(static_cast<unsigned>(std::round(std::sqrt(low * high) / binHz)),
                               1U, lastBin);
        }
        bins_[band] = {first, std::max(first + 1, end)};
        low = high;
    }
    reset();
}

void Visualizer::reset() noexcept {
    filled_ = 0;
    last_.reset();
    smoothed_.bands = config_.bands;
    smoothed_.db.fill(visualizerFloorDb);
}

void Visualizer::setFpsCap(std::optional<unsigned> cap) noexcept {
    fps_ = std::clamp(cap.value_or(config_.fps), 1U, config_.fps);
}

std::optional<VisualizerFrame> Visualizer::push(std::span<const float> interleaved,
                                                 core::MonoTime now) noexcept {
    std::optional<VisualizerFrame> result;
    for (std::size_t offset = 0; offset + format_.channels <= interleaved.size();
         offset += format_.channels) {
        float mono = 0.0F;
        for (unsigned ch = 0; ch < format_.channels; ++ch) {
            const auto sample = interleaved[offset + ch];
            if (std::isfinite(sample)) {
                mono += std::clamp(sample, -1.0F, 1.0F);
            }
        }
        samples_[filled_] = mono * (hann_[filled_] / static_cast<float>(format_.channels));
        if (++filled_ == config_.fftSize) {
            filled_ = 0;
            const auto interval = std::chrono::ceil<core::MonoDuration>(
                std::chrono::duration<double>(1.0 / fps_));
            if (!last_ || now - *last_ >= interval) {
                result = analyze(now);
            }
        }
    }
    return result;
}

VisualizerFrame Visualizer::analyze(core::MonoTime now) noexcept {
    (void)fft_.transform(samples_);
    const auto elapsed = last_ ? std::chrono::duration<float>(now - *last_).count()
                               : static_cast<float>(config_.fftSize) / static_cast<float>(format_.rate);
    last_ = now;
    for (unsigned band = 0; band < config_.bands; ++band) {
        float peak = 0;
        for (auto k = bins_[band].first; k < bins_[band].end; ++k) {
            peak = std::max(peak, std::abs(samples_[k]));
        }
        const auto magnitude = peak > 0.0F ? 20.0F * std::log10(peak * normalization_) : visualizerFloorDb;
        const auto target = std::max(visualizerFloorDb, magnitude);
        auto& current = smoothed_.db[band];
        const float time = target > current ? config_.attackSeconds : config_.decaySeconds;
        current += -std::expm1(-elapsed / time) * (target - current);
    }
    return smoothed_;
}

} // namespace jgt::audio
