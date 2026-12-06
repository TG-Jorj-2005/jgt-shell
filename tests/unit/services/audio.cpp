#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <numbers>
#include <numeric>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <jgt/audio/pw_cli_backend.hpp>
#include <jgt/audio/service.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/unique_fd.hpp>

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

constexpr std::string_view duplicateSink =
    R"({"id":35,"type":"PipeWire:Interface:Node","info":{"props":{"media.class":"Audio/Sink","node.name":"jgt-test-sink","object.serial":123}}})";
constexpr std::string_view fixtureSerial = "4294967297";

std::string readDump() {
    std::ifstream input(JGT_AUDIO_FIXTURE);
    REQUIRE(input.good());
    return {std::istreambuf_iterator<char>(input), {}};
}

class MonitorFixture {
public:
    MonitorFixture() {
        char name[] = "/tmp/jgt-audio-test.XXXXXX";
        REQUIRE(::mkdtemp(name));
        directory_ = name;
        input_ = directory_ + "/monitor";
    }

    ~MonitorFixture() {
        ::unlink(input_.c_str());
        ::rmdir(directory_.c_str());
    }

    os::UniqueFd fifo() const {
        REQUIRE(::mkfifo(input_.c_str(), S_IRUSR | S_IWUSR) == 0);
        os::UniqueFd fd(::open(input_.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC));
        REQUIRE(fd);
        return fd;
    }

    void file(std::string_view document) const {
        std::ofstream output(input_);
        output << document;
        output.close();
        REQUIRE(output.good());
    }

    PwCliOptions options() const {
        return {.pwDump = JGT_PROCESS_TEST_CHILD, .wpctl = JGT_PROCESS_TEST_CHILD,
            .pwCat = JGT_PROCESS_TEST_CHILD,
            .environment = {"JGT_TEST_MONITOR_INPUT=" + input_,
                            "JGT_TEST_CAPTURE_SERIAL=" + std::string(fixtureSerial)}};
    }

private:
    std::string directory_;
    std::string input_;
};

bool sendDocument(const os::UniqueFd& fd, std::string_view document) {
    return ::write(fd.get(), document.data(), document.size()) == static_cast<ssize_t>(document.size());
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
    detail::PwState pw;
    REQUIRE(pw.apply(readDump()));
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
    CHECK(pw.captureSerial(31) == 4294967297ULL);
    CHECK_FALSE(pw.captureSerial(32));

    REQUIRE(pw.apply(R"([{"id":31,"type":"PipeWire:Interface:Node","info":{"params":{"Props":[{"mute":true}]}}}])"));
    REQUIRE(pw.node(31));
    CHECK(pw.node(31)->muted);
    CHECK(pw.node(31)->volume == 0.5F);
    CHECK(pw.captureSerial(31) == 4294967297ULL);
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

TEST_CASE("PipeWire capture refuses duplicate sink names", "[audio]") {
    MonitorFixture fixture;
    const auto fd = fixture.fifo();
    auto dump = readDump();
    dump.replace(dump.rfind(']'), 1, "," + std::string(duplicateSink) + "]");
    REQUIRE(sendDocument(fd, dump));
    auto loop = os::EventLoop::create();
    REQUIRE(loop);
    auto backend = makePwCliBackend(**loop, fixture.options());
    REQUIRE(backend);
    AudioState state;
    REQUIRE((*backend)->start([&](AudioState value) {
        state = std::move(value);
        (*loop)->stop();
    }, {}));
    auto guard = (*loop)->after(1s, [&] { (*loop)->stop(); });
    REQUIRE(guard);
    REQUIRE((*loop)->run());
    REQUIRE(state.sinks.size() == 2);
    CHECK_FALSE(state.defaultSink);
    for (const auto& sink : state.sinks) {
        const auto capture = (*backend)->startCapture(sink.id, {}, [](auto) {}, {});
        REQUIRE_FALSE(capture);
        CHECK(capture.error().code == ErrorCode::AUDIO_002);
    }
}

TEST_CASE("PipeWire capture stops when the verified sink binding is lost", "[audio]") {
    auto initial = readDump();
    std::string update;
    SECTION("same ID and name with a different serial") {
        update = initial;
        update.replace(update.find(fixtureSerial), fixtureSerial.size(), "4294967300");
    }
    SECTION("node removed") {
        update = R"([{"id":31,"info":null}])";
    }
    SECTION("name becomes ambiguous") {
        update = "[" + std::string(duplicateSink) + "]";
    }
    MonitorFixture fixture;
    const auto fd = fixture.fifo();
    REQUIRE(sendDocument(fd, initial));
    auto loop = os::EventLoop::create();
    REQUIRE(loop);
    auto backend = makePwCliBackend(**loop, fixture.options());
    REQUIRE(backend);
    bool admission = false;
    bool sent = false;
    bool failed = false;
    std::optional<ErrorCode> fault;
    std::uint64_t monitorFds = 0;
    AudioBackend::CaptureHandle handle;
    REQUIRE((*backend)->start([&](AudioState state) {
        if (handle || !state.defaultSink) {
            return;
        }
        monitorFds = (*backend)->resources().fds;
        auto capture = (*backend)->startCapture(*state.defaultSink, {}, [&](std::span<const float> samples) {
            if (samples.size() == 2 && samples[0] == 0.25F && samples[1] == -0.25F) {
                sent = sendDocument(fd, update);
            }
        }, [&] {
            failed = true;
            (*loop)->stop();
        });
        admission = capture.has_value();
        if (capture) {
            handle = std::move(*capture);
        }
    }, [&](ErrorCode code, unsigned) { fault = code; }));
    auto guard = (*loop)->after(1s, [&] { (*loop)->stop(); });
    REQUIRE(guard);
    REQUIRE((*loop)->run());
    CHECK(admission);
    CHECK(sent); // The fake pw-cat produces frames only for the expected serial argv.
    CHECK(failed);
    CHECK(fault == ErrorCode::AUDIO_002);
    CHECK((*backend)->resources().fds == monitorFds);
}

TEST_CASE("PipeWire monitor deadlines invalidate the audio service", "[audio]") {
    MonitorFixture fixture;
    const auto fd = fixture.fifo();
    bool expectReady = false;
    SECTION("monitor emits no document bytes") {
        // Leave the FIFO empty and open.
    }
    SECTION("stalled initial document") {
        REQUIRE(sendDocument(fd, "["));
    }
    SECTION("stalled partial document after a complete snapshot") {
        REQUIRE(sendDocument(fd, readDump() + "["));
        expectReady = true;
    }
    auto loop = os::EventLoop::create();
    REQUIRE(loop);
    auto options = fixture.options();
    options.documentTimeout = 75ms;
    auto backend = makePwCliBackend(**loop, std::move(options));
    REQUIRE(backend);
    auto service = AudioService::create(std::move(*backend));
    REQUIRE(service);
    auto& audio = **service;
    REQUIRE(audio.initialize());
    std::optional<core::MonoTime> ready;
    std::optional<core::MonoTime> unavailable;
    auto health = audio.health().subscribe([&](const auto& revision) {
        if (revision.value && revision.value->state == core::LifecycleState::Unavailable) {
            unavailable = core::monoNow();
            (*loop)->stop();
        }
    });
    auto state = audio.state().subscribe([&](const auto& revision) {
        if (revision.availability == core::Availability::Available) {
            ready = core::monoNow();
        }
    });
    REQUIRE(health);
    REQUIRE(state);
    const auto started = core::monoNow();
    REQUIRE(audio.activate());
    auto guard = (*loop)->after(400ms, [&] { (*loop)->stop(); });
    REQUIRE(guard);
    REQUIRE((*loop)->run());
    CHECK(ready.has_value() == expectReady);
    REQUIRE(unavailable);
    const auto elapsed = *unavailable - ready.value_or(started);
    CHECK(elapsed >= 65ms);
    CHECK(elapsed < 175ms);
    CHECK(audio.state().snapshot().availability == core::Availability::Unavailable);
    CHECK_FALSE(audio.state().snapshot().value);
    REQUIRE(audio.health().snapshot().value);
    CHECK(audio.health().snapshot().value->reason == ErrorCode::AUDIO_001);
}

TEST_CASE("PipeWire monitor rejects an over-budget JSON document without publishing it", "[audio]") {
    auto dump = readDump();
    dump.resize(dump.rfind(']'));
    for (std::size_t i = 0; i < detail::PwState::maxJsonNodes; ++i) {
        dump += ",0";
    }
    dump += ']';
    MonitorFixture fixture;
    fixture.file(dump);
    auto loop = os::EventLoop::create();
    REQUIRE(loop);
    auto backend = makePwCliBackend(**loop, fixture.options());
    REQUIRE(backend);
    std::vector<AudioState> published;
    std::optional<ErrorCode> fault;
    REQUIRE((*backend)->start([&](AudioState state) { published.push_back(std::move(state)); },
        [&](ErrorCode code, unsigned) {
            fault = code;
            (*loop)->stop();
        }));
    auto guard = (*loop)->after(1s, [&] { (*loop)->stop(); });
    REQUIRE(guard);
    REQUIRE((*loop)->run());
    CHECK(fault == ErrorCode::AUDIO_001);
    CHECK(published == std::vector<AudioState>{AudioState{}});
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
