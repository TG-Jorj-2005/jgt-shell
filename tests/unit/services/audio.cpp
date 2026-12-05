#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <numbers>
#include <numeric>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <jgt/audio/service.hpp>

#include "pw_protocol.hpp"

using namespace jgt;
using namespace jgt::audio;
using namespace std::chrono_literals;
using Catch::Approx;

namespace {

float sine(std::size_t sample, unsigned bin, unsigned size) {
    return std::sin(2.0F * std::numbers::pi_v<float> * static_cast<float>(sample) *
                    static_cast<float>(bin) / static_cast<float>(size));
}

class TestBackend final : public AudioBackend {
public:
    Result<void> start(StateUpdate update, Fault fault) override {
        update_ = std::move(update);
        fault_ = std::move(fault);
        return {};
    }
    void stop() noexcept override {
        update_ = {};
        fault_ = {};
    }

    Result<void> setVolume(NodeId, float, Completion) override { return {}; }
    Result<void> setMute(NodeId, bool, Completion) override { return {}; }
    Result<void> setDefault(NodeId, Completion) override { return {}; }

    Result<CaptureHandle> startCapture(NodeId sink, CaptureFormat, Frames frames, core::Task failed) override {
        REQUIRE_FALSE(capturing);
        REQUIRE(sink == 31);
        ++starts;
        capturing = true;
        frames_ = std::move(frames);
        failed_ = std::move(failed);
        return CaptureHandle([this]() noexcept { capturing = false; });
    }
    core::ResourceUsage resources() const noexcept override { return {}; }

    void ready() {
        AudioState state;
        state.availability = core::Availability::Available;
        state.stale = false;
        state.sinks.push_back({31, "jgt-test-sink", {}, NodeKind::Sink});
        state.defaultSink = 31;
        update_(std::move(state));
    }
    void loseConnection() {
        update_({});
        fault_(ErrorCode::AUDIO_001, 1);
    }
    void sendSamples() {
        if (capturing) {
            std::array<float, 4096> samples{};
            frames_(samples);
        }
    }
    void failCapture() {
        capturing = false;
        fault_(ErrorCode::AUDIO_002, 0);
        failed_();
    }

    bool capturing = false;
    unsigned starts = 0;

private:
    StateUpdate update_;
    Fault fault_;
    Frames frames_;
    core::Task failed_;
};

} // namespace

TEST_CASE("Radix-2 audio FFT locates a sine and preserves Parseval energy", "[audio]") {
    constexpr unsigned size = 1024;
    constexpr unsigned bin = 64;
    auto fft = Fft::create(size);
    REQUIRE(fft);
    REQUIRE_FALSE(Fft::create(1000));
    std::vector<std::complex<float>> data(size);
    for (unsigned i = 0; i < size; ++i) {
        data[i] = sine(i, bin, size);
    }
    const auto energy = [](const auto& points) {
        return std::accumulate(points.begin(), points.end(), 0.0,
            [](double sum, auto sample) { return sum + std::norm(sample); });
    };
    const auto inputEnergy = energy(data);
    REQUIRE(fft->transform(data));
    const auto positive = std::span(data).first(size / 2);
    const auto peak = std::ranges::max_element(positive, {}, [](auto point) { return std::norm(point); });
    CHECK(peak - positive.begin() == bin);
    CHECK(energy(data) / size == Approx(inputEnergy).margin(1e-3));

    std::ranges::fill(data, std::complex<float>{});
    data[19] = 1.0F;
    REQUIRE(fft->transform(data));
    for (const auto point : data) {
        REQUIRE(std::abs(point) == Approx(1).margin(1e-5));
    }
}

TEST_CASE("Visualizer maps logarithmic bands, downmixes, smooths and caps publication", "[audio]") {
    constexpr VisualizerConfig config{.fftSize = 1024, .bands = 4, .minHz = 125, .maxHz = 8000, .fps = 120};
    auto visualizer = Visualizer::create(config);
    REQUIRE(visualizer);
    visualizer->setFpsCap(30);
    std::array<float, 2 * config.fftSize> samples{};
    for (unsigned i = 0; i < config.fftSize; ++i) {
        samples[2 * i] = samples[2 * i + 1] = sine(i, 32, config.fftSize);
    }
    const auto start = core::MonoTime{};
    auto first = visualizer->push(samples, start);
    REQUIRE(first);
    CHECK(first->bands == 4);
    const auto bands = std::span(first->db).first(4);
    CHECK(std::ranges::max_element(bands) - bands.begin() == 2);
    CHECK_FALSE(visualizer->push(samples, start + 20ms));
    auto second = visualizer->push(samples, start + 40ms);
    REQUIRE(second);
    CHECK(second->db[2] > first->db[2]);

    for (unsigned i = 0; i < config.fftSize; ++i) {
        samples[2 * i + 1] = -samples[2 * i];
    }
    auto decay = visualizer->push(samples, start + 80ms);
    REQUIRE(decay);
    CHECK(decay->db[2] < second->db[2]);
    CHECK(decay->db[2] > visualizerFloorDb);
    visualizer->reset();
    auto silence = visualizer->push(samples, start + 80ms);
    REQUIRE(silence);
    CHECK(silence->db[2] == visualizerFloorDb);
}

TEST_CASE("PipeWire JSON splitter frames partial and concatenated arrays", "[audio]") {
    detail::JsonDocuments splitter;
    std::vector<std::string> documents;
    const detail::JsonDocuments::Document collect = [&](std::string_view document) -> Result<void> {
        documents.emplace_back(document);
        return {};
    };
    const std::string first = R"json([{"key":"} [ \" \\","nested":[{}]}])json";
    const std::string bytes = " \n" + first + "[]\n[1, 2]\t";
    for (const auto& c : bytes) {
        REQUIRE(splitter.push(std::string_view(&c, 1), collect));
    }
    REQUIRE(documents == std::vector<std::string>{first, "[]", "[1, 2]"});
    CHECK_FALSE(splitter.push("[}", collect));

    detail::JsonDocuments limited(4);
    REQUIRE(limited.push("[   ", collect));
    const auto oversized = limited.push("]", collect);
    REQUIRE_FALSE(oversized);
    CHECK(oversized.error().code == ErrorCode::AUDIO_001);
    CHECK(limited.push("[  ]", collect));
}

TEST_CASE("PipeWire monitor applies nodes, defaults, deltas and removals", "[audio]") {
    std::ifstream input(JGT_AUDIO_FIXTURE);
    REQUIRE(input.good());
    const std::string fixture{std::istreambuf_iterator<char>(input), {}};
    detail::PwState pw;
    REQUIRE(pw.apply(fixture));
    auto state = pw.snapshot();
    CHECK(state.availability == core::Availability::Available);
    CHECK_FALSE(state.stale);
    REQUIRE(state.sinks.size() == 1);
    CHECK(state.sinks[0] == AudioNode{31, "jgt-test-sink", "JGT test sink", NodeKind::Sink, 0.5F, false, 2});
    REQUIRE(state.sources.size() == 1);
    CHECK(state.sources[0].channels == 1);
    CHECK(state.sources[0].muted);
    CHECK(state.sources[0].volume == 1.5F);
    CHECK(state.defaultSink == 31);
    CHECK(state.defaultSource == 32);

    REQUIRE(pw.apply(R"([{"id":31,"type":"PipeWire:Interface:Node","info":{"params":{"Props":[{"mute":true}]}}}])"));
    REQUIRE(pw.node(31));
    CHECK(pw.node(31)->muted);
    CHECK(pw.node(31)->volume == 0.5F);
    REQUIRE(pw.apply(R"([
        {"id":34,"type":"PipeWire:Interface:Metadata","props":{"metadata.name":"default"},
         "metadata":[
            {"subject":42,"key":"default.audio.sink","value":{"name":"jgt-test-sink"}},
            {"subject":0,"key":"default.audio.source","value":{"name":"jgt-test-source"}}
         ]}
    ])"));
    CHECK_FALSE(pw.snapshot().defaultSink);
    CHECK(pw.snapshot().defaultSource == 32);
    REQUIRE(pw.apply(R"([{"id":34,"info":null},{"id":31,"info":null}])"));
    state = pw.snapshot();
    CHECK(state.sinks.empty());
    CHECK_FALSE(state.defaultSink);
    CHECK_FALSE(state.defaultSource);
    CHECK_FALSE(pw.apply("[invalid]"));
}

TEST_CASE("wpctl argv is explicit and volume formatting is bounded", "[audio]") {
    using detail::volumeArgv;
    const auto args = volumeArgv("/usr/bin/wpctl", 31, 0.42F);
    REQUIRE(args);
    CHECK(*args == std::vector<std::string>{"/usr/bin/wpctl", "set-volume", "31", "0.42"});
    CHECK(volumeArgv("/usr/bin/wpctl", 31, -1.0F)->back() == "0.00");
    CHECK(volumeArgv("/usr/bin/wpctl", 31, -0.0F)->back() == "0.00");
    CHECK(volumeArgv("/usr/bin/wpctl", 31, 2.0F)->back() == "1.50");
    CHECK_FALSE(volumeArgv("/usr/bin/wpctl", 31, std::numeric_limits<float>::quiet_NaN()));
    CHECK(detail::actionArgv("/usr/bin/wpctl", "set-mute", 31, "1") ==
          std::vector<std::string>{"/usr/bin/wpctl", "set-mute", "31", "1"});
    CHECK(detail::actionArgv("/usr/bin/wpctl", "set-default", 32) ==
          std::vector<std::string>{"/usr/bin/wpctl", "set-default", "32"});
}

TEST_CASE("Audio service shares capture, clears failed samples and reconnects only while visible", "[audio]") {
    auto backend = std::make_unique<TestBackend>();
    auto* fake = backend.get();
    auto service = AudioService::create(std::move(backend));
    REQUIRE(service);
    auto& audio = **service;
    REQUIRE(audio.initialize());
    REQUIRE(audio.activate());
    fake->ready();
    CHECK(audio.health().snapshot().value->state == core::LifecycleState::Ready);
    CHECK_FALSE(fake->capturing);

    auto left = audio.subscribeVisualizer([](const auto&) {});
    auto right = audio.subscribeVisualizer([](const auto&) {});
    REQUIRE(left);
    REQUIRE(right);
    CHECK(fake->capturing);
    CHECK(fake->starts == 1);
    CHECK(audio.resources().subscriptions == 2);
    left->cancel();
    CHECK(fake->capturing);
    fake->sendSamples();
    REQUIRE(audio.visualizerSnapshot().value);
    CHECK(audio.visualizerSnapshot().value->bands == 32);
    fake->failCapture();
    CHECK_FALSE(fake->capturing);
    CHECK(audio.visualizerSnapshot().value->bands == 0);
    CHECK(audio.health().snapshot().value->reason == ErrorCode::AUDIO_002);

    fake->loseConnection();
    CHECK(audio.state().snapshot().availability == core::Availability::Unavailable);
    CHECK(audio.health().snapshot().value->reason == ErrorCode::AUDIO_001);
    fake->ready();
    CHECK(fake->capturing);
    CHECK(fake->starts == 2);
    right->cancel();
    CHECK_FALSE(fake->capturing);
    CHECK(audio.resources().subscriptions == 0);
}
