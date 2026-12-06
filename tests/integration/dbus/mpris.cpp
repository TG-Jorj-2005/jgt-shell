#include <algorithm>
#include <array>
#include <functional>
#include <iostream>

#include <jgt/os/event_loop.hpp>
#include <jgt/services/media.hpp>

namespace {

using namespace std::chrono_literals;
using namespace jgt;
using namespace jgt::services;

const dbus::Endpoint control{"org.jgt.Test.Mpris", "/org/jgt/Test/Mpris", "org.jgt.Test.Mpris"};

class Scenario {
public:
    Scenario(os::EventLoop& eventLoop, const char* address)
        : loop(eventLoop), bus(loop, {dbus::BusKind::Session, std::string(address)}), media(loop, bus) {}

    ~Scenario() { media.shutdown(); }

    bool run() {
        if (!media.initialize() || !media.activate() || !bus.start()) return false;
        add("two distinct owners discovered with bounded properties", [&] {
            auto state = snapshot();
            auto first = byIdentity("first");
            auto second = byIdentity("second");
            return state && state->players.size() == 2 && first && second && first->desktopEntry == "fixture" &&
                   first->volume == 1.0 && first->metadata && second->metadata && second->shuffle == false &&
                   first->loop == LoopStatus::None && state->activeOwner == first->owner;
        }, [&] {
            oldOwner = byIdentity("second")->owner;
            counts(0, 0);
        });
        add("release an alias without removing its player", [] { return true; }, [&] { stage("drop-alias"); });
        add("second player starts playing and becomes active", [] { return true; }, [&] { stage("update"); });
        add("status and metadata change arrive", [&] {
            auto state = snapshot();
            auto second = byIdentity("second");
            return state && state->players.size() == 2 && second && state->activeOwner == second->owner &&
                   second->playback == PlaybackStatus::Playing && second->metadata &&
                   second->metadata->trackId == "/track/updated" &&
                   second->metadata->title == "PRIVATE_MOCK_TRACK_updated";
        }, [&] { stage("seeked"); });
        add("Seeked establishes position even without a position consumer", [&] {
            const auto second = byIdentity("second");
            return second && second->position && second->position->value == 4s;
        }, [&] {
            auto refused = media.dispatch(oldOwner, MediaTransport::Next, core::deadlineAfter(2s),
                [&](auto) { stop("Disabled Next unexpectedly completed"); });
            if (refused || refused.error().code != ErrorCode::MPRIS_002) {
                stop("Disabled Next was not refused");
                return;
            }
            counts(0, 0);
        });
        add("PlayPause round trip", [] { return true; }, [&] { action(MediaTransport::PlayPause); });
        add("pause updates state and active selection", [&] {
            auto second = byIdentity("second");
            auto first = byIdentity("first");
            auto state = snapshot();
            return first && second && state->activeOwner == first->owner && second->playback == PlaybackStatus::Paused;
        }, [&] { stage("bad"); });
        add("wrong metadata variant clears only metadata and reports DBUS-003", [&] {
            auto second = byIdentity("second");
            auto health = media.health().snapshot().value;
            auto first = byIdentity("first");
            return first && second && !second->metadata && second->canSeek &&
                   second->playback == PlaybackStatus::Paused && first->metadata && health && health->reason == ErrorCode::DBUS_003;
        }, [&] { stage("restore"); });
        add("restored metadata revalidates SetPosition against the current track", [&] {
            auto second = byIdentity("second");
            return second && second->metadata && second->metadata->trackId == "/track/restored";
        }, [&] {
            auto refused = media.dispatch(oldOwner, MediaSetPosition{"/track/updated", 5s}, core::deadlineAfter(2s),
                [&](auto) { stop("Stale track unexpectedly completed"); });
            if (refused || refused.error().code != ErrorCode::MPRIS_002) {
                stop("Stale SetPosition was not refused");
                return;
            }
            action(MediaSetPosition{"/track/restored", 5s});
        });
        add("SetPosition uses the object-path wire type and receives Seeked", [&] {
            const auto second = byIdentity("second");
            return second && second->position && second->position->value == 5s;
        }, [&] { action(MediaSeek{2s}); });
        add("Seek uses the signed 64-bit offset and receives Seeked", [&] {
            const auto second = byIdentity("second");
            return second && second->position && second->position->value == 7s;
        }, [&] { action(MediaSetVolume{-0.5}); });
        add("Volume is clamped before the property write", [&] {
            const auto second = byIdentity("second");
            return second && second->volume == 0.0;
        }, [&] {
            positionSubscribed = core::monoNow();
            for (std::size_t index = 0; index < positions.size(); ++index) {
                auto result = media.subscribePosition(oldOwner, [&, index](const auto& revision) {
                    if (revision.value && *revision.value && (*revision.value)->value == 7s) {
                        positionSamples[index] = (*revision.value)->sampledAt;
                    }
                });
                if (!result) {
                    stop("Could not subscribe to position");
                    return;
                }
                positions[index] = std::move(*result);
            }
        });
        add("two position subscribers share one read", [&] {
            return positionSamples[0] > positionSubscribed && positionSamples[1] == positionSamples[0];
        }, [&] {
            for (auto& position : positions) position.cancel();
            stoppedPolling = core::deadlineAfter(1100ms);
            counts(1, 1);
        });
        add("releasing subscription stops polling", [&] { return core::monoNow() >= stoppedPolling; },
            [&] { counts(1, 1); });
        add("remove second player", [] { return true; }, [&] { stage("vanish-second"); });
        add("vanished owner is removed and accepts no actions", [&] {
            auto state = snapshot();
            return state && state->players.size() == 1 && byIdentity("first");
        }, [&] {
            auto rejected = media.dispatch(oldOwner, MediaTransport::Play, core::deadlineAfter(2s),
                [&](auto) { stop("Vanished owner unexpectedly completed"); });
            if (rejected || rejected.error().code != ErrorCode::MPRIS_001) stop("Vanished owner accepted action");
            else stage("vanish-first");
        });
        add("an empty player list is unavailable and has no active player", [&] {
            const auto state = snapshot();
            const auto health = media.health().snapshot().value;
            return state && state->players.empty() && state->availability == core::Availability::Unavailable &&
                   !state->activeOwner && health && health->state == core::LifecycleState::Unavailable;
        }, [&] { stage("restart"); });
        add("replacement gets a new owner and fresh state", [&] {
            auto restarted = byIdentity("restarted");
            auto state = snapshot();
            return state && state->players.size() == 1 && restarted && restarted->owner != oldOwner &&
                   restarted->metadata && state->activeOwner == restarted->owner;
        }, [] {});

        deadline = core::deadlineAfter(12s);
        tick();
        const auto result = loop.run();
        return result && !failed && step == steps.size();
    }

private:
    struct Step {
        const char* name;
        std::function<bool()> ready;
        std::function<void()> perform;
    };

    std::shared_ptr<const MediaState> snapshot() const { return media.state().snapshot().value; }

    std::optional<MediaPlayer> byIdentity(std::string_view identity) const {
        const auto state = snapshot();
        if (!state) return {};
        const auto found = std::ranges::find_if(state->players, [&](const auto& entry) {
            return entry.identity && *entry.identity == identity;
        });
        if (found == state->players.end()) return {};
        return *found;
    }

    void add(const char* name, std::function<bool()> ready, std::function<void()> perform) {
        steps.push_back({name, std::move(ready), std::move(perform)});
    }

    void stop(const char* problem) {
        std::cerr << problem << '\n';
        failed = true;
        loop.stop();
    }

    void tick() {
        if (failed || (!waiting && step == steps.size())) {
            loop.stop();
            return;
        }
        if (core::monoNow() >= deadline) {
            stop(step < steps.size() ? steps[step].name : "Timed out waiting for final reply");
            return;
        }
        if (!waiting && steps[step].ready()) {
            steps[step++].perform();
            if (failed) return;
        }
        auto next = loop.after(10ms, [&] { tick(); });
        if (next) timer = std::move(*next);
        else stop("Could not arm scenario timer");
    }

    void stage(std::string name) {
        const std::array args{dbus::BasicValue(std::move(name))};
        submit(bus.call(control, "Stage", args, {}, core::deadlineAfter(2s), [&](auto result) {
            waiting = false;
            if (!result) stop("Fixture stage failed");
        }));
    }

    void counts(std::uint32_t expectedPlayPause, std::uint32_t expectedPosition) {
        const std::array types{dbus::BasicType::UInt32, dbus::BasicType::UInt32, dbus::BasicType::UInt32};
        submit(bus.call(control, "Counts", {}, types, core::deadlineAfter(2s),
            [&, expectedPlayPause, expectedPosition](auto result) {
                waiting = false;
                if (!result || std::get<std::uint32_t>((*result)[0]) != expectedPlayPause ||
                    std::get<std::uint32_t>((*result)[1]) != 0 ||
                    std::get<std::uint32_t>((*result)[2]) != expectedPosition) {
                    stop("Unexpected mock call counts");
                }
            }));
    }

    void submit(Result<core::Subscription> result) {
        if (!result) stop("Could not call the mock fixture");
        else {
            pending = std::move(*result);
            waiting = true;
        }
    }

    void action(const MediaAction& command) {
        waiting = true;
        auto result = media.dispatch(oldOwner, command, core::deadlineAfter(2s), [&](auto outcome) {
            waiting = false;
            if (!outcome) stop("Media action failed");
        });
        if (!result) stop("Media action was refused");
    }

    os::EventLoop& loop;
    dbus::BusConnection bus;
    MediaService media;
    std::vector<Step> steps;
    std::string oldOwner;
    core::Subscription timer;
    core::Subscription pending;
    std::array<core::Subscription, 2> positions;
    core::MonoTime deadline;
    std::array<core::MonoTime, 2> positionSamples{};
    core::MonoTime positionSubscribed{};
    core::MonoTime stoppedPolling{};
    std::size_t step = 0;
    bool waiting = false;
    bool failed = false;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || !std::string_view(argv[1]).starts_with("unix:")) return 1;
    auto loop = jgt::os::EventLoop::create();
    if (!loop) return 1;
    Scenario test(**loop, argv[1]);
    return test.run() ? 0 : 1;
}
