#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>

#include <unistd.h>

#include <jgt/audio/pw_cli_backend.hpp>
#include <jgt/os/event_loop.hpp>

namespace {

using namespace jgt;
using namespace jgt::audio;
using namespace std::chrono_literals;

std::optional<std::set<pid_t>> children() {
    const auto pid = std::to_string(::getpid());
    std::ifstream input("/proc/" + pid + "/task/" + pid + "/children");
    if (!input) {
        return std::nullopt;
    }
    std::set<pid_t> result;
    for (pid_t child; input >> child;) {
        result.insert(child);
    }
    return result;
}

class RoundTrip {
public:
    RoundTrip(os::EventLoop& loop, AudioBackend& backend)
        : loop_(loop), backend_(backend) {}

    bool run() {
        auto started = backend_.start([this](AudioState state) { state_ = std::move(state); },
            [this](ErrorCode code, unsigned) {
                if (code == ErrorCode::AUDIO_002) {
                    fail("Capture fault");
                }
            });
        if (!started) {
            fail("Backend admission failed");
            return false;
        }
        tick();
        const auto result = loop_.run();
        backend_.stop();
        return result && passed_;
    }

private:
    enum class Step { Find, Volume, Mute, Capture, Release };

    void fail(std::string_view message) {
        std::cerr << "PipeWire integration failed at step " << static_cast<int>(step_)
                  << ": " << message << '\n';
        loop_.stop();
    }

    bool begin(Result<void> admitted) {
        if (!admitted) {
            fail("Action admission failed");
            return false;
        }
        return true;
    }

    void tick() {
        const auto sink = std::ranges::find(state_.sinks, "jgt-test-sink", &AudioNode::name);
        const bool present = sink != state_.sinks.end();
        switch (step_) {
        case Step::Find:
            if (present && state_.defaultSink == sink->id) {
                step_ = Step::Volume;
                if (!begin(backend_.setVolume(sink->id, 0.42F, completion()))) {
                    return;
                }
            }
            break;
        case Step::Volume:
            // The backend publishes the same perceptual scale that setVolume accepts.
            if (actionDone_ && present && std::abs(sink->volume - 0.42F) < 0.005F) {
                step_ = Step::Mute;
                actionDone_ = false;
                if (!begin(backend_.setMute(sink->id, true, completion()))) {
                    return;
                }
            }
            break;
        case Step::Mute:
            if (actionDone_ && present && sink->muted) {
                baseline_ = children();
                auto capture = backend_.startCapture(sink->id, {}, [this](std::span<const float> samples) {
                    if (samples.size() % 2 != 0) {
                        fail("Capture returned an incomplete stereo frame");
                    }
                    samples_ += samples.size();
                }, [this] { fail("Capture failed"); });
                if (!baseline_ || !capture) {
                    fail("Capture admission or child inspection failed");
                    return;
                }
                capture_ = std::move(*capture);
                step_ = Step::Capture;
            }
            break;
        case Step::Capture:
            if (samples_ != 0) {
                auto running = children();
                if (!running || running->size() != baseline_->size() + 1) {
                    fail("Expected one capture child");
                    return;
                }
                capture_.cancel();
                if (children() != baseline_) {
                    fail("Capture child survived handle release");
                    return;
                }
                releasedSamples_ = samples_;
                releasedAt_ = core::monoNow();
                step_ = Step::Release;
            }
            break;
        case Step::Release:
            if (samples_ != releasedSamples_) {
                fail("Capture delivered samples after release");
                return;
            }
            if (core::monoNow() - releasedAt_ >= 150ms) {
                passed_ = true;
                loop_.stop();
                return;
            }
            break;
        }
        if (core::monoNow() >= deadline_) {
            fail("Timed out");
            return;
        }
        auto timer = loop_.at(core::deadlineAfter(25ms), [this] { tick(); });
        if (!timer) {
            fail("Could not arm test timer");
            return;
        }
        timer_ = std::move(*timer);
    }

    AudioBackend::Completion completion() {
        return [this](Result<void> result) {
            if (result) {
                actionDone_ = true;
            } else {
                fail("Action failed");
            }
        };
    }

    os::EventLoop& loop_;
    AudioBackend& backend_;
    Step step_ = Step::Find;
    AudioState state_;
    bool actionDone_ = false;
    bool passed_ = false;
    const core::MonoTime deadline_ = core::deadlineAfter(15s);
    std::size_t samples_ = 0;
    std::size_t releasedSamples_ = 0;
    core::MonoTime releasedAt_{};
    std::optional<std::set<pid_t>> baseline_;
    AudioBackend::CaptureHandle capture_;
    core::TimerHandle timer_;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 5 || std::getenv("PIPEWIRE_REMOTE")) {
        std::cerr << "Run the test inside run_private.sh\n";
        return 1;
    }
    PwCliOptions options{argv[2], argv[3], argv[4], {}};
    for (const std::string_view name : {"XDG_RUNTIME_DIR", "PIPEWIRE_RUNTIME_DIR", "XDG_CONFIG_HOME",
             "XDG_STATE_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "HOME", "DBUS_SESSION_BUS_ADDRESS",
             "DBUS_SYSTEM_BUS_ADDRESS"}) {
        const auto key = std::string(name);
        const auto* value = std::getenv(key.c_str());
        if (!value || ((name == "XDG_RUNTIME_DIR" || name == "PIPEWIRE_RUNTIME_DIR") &&
                       std::string_view(value) != argv[1])) {
            std::cerr << "Missing private test environment\n";
            return 1;
        }
        options.environment.push_back(key + "=" + value);
    }
    auto loop = os::EventLoop::create();
    if (!loop) {
        std::cerr << "Could not create integration event loop\n";
        return 1;
    }
    auto backend = makePwCliBackend(**loop, std::move(options));
    if (!backend) {
        std::cerr << "Could not construct integration audio backend\n";
        return 1;
    }
    return RoundTrip(**loop, **backend).run() ? 0 : 1;
}
